#include "inside.h"

/* The way from the bytes to the dots, whatever kind of file it is. */

/* An amount of work that takes 1 to 2 ms in QEMU without KVM. */
#ifndef SLICE
#define SLICE 40000
#endif

/* More dots than this would take too long, and nobody puts them in a page. But
 * a small file can say that it has more than that. */
#define DOTS_MOST 40000000
#define SIDE_MOST 65535         /* and so many in one direction, */
#define WIDEST    32767         /* or on the screen */

const char is_damaged[] = "is damaged.";
const char is_cut_off[] = "ends too early.";
const char is_too_large[] = "is too large.";
const char is_unknown[] = "isn't a picture that OctoOS can read.";
const char picture_no_memory[] = "needs more memory than there is.";

static const struct format *const formats[] = {
    0, &gif_format, &png_format, &jpeg_format, &bmp_format
};

enum picture_kind picture_kind(const void *bytes, int n)
{
    static const struct {
        enum picture_kind kind;
        int n;
        const char *bytes;
    } begins[] = {
        { PICTURE_GIF, 6, "GIF87a" }, { PICTURE_GIF, 6, "GIF89a" },
        { PICTURE_PNG, 8, "\x89PNG\r\n\x1A\n" },
        { PICTURE_JPEG, 3, "\xFF\xD8\xFF" }, { PICTURE_BMP, 2, "BM" },
    };
    for (unsigned i = 0; i < sizeof(begins) / sizeof(begins[0]); i++)
        if (n >= begins[i].n &&
            memcmp(bytes, begins[i].bytes, (size_t)begins[i].n) == 0)
            return begins[i].kind;
    return PICTURE_UNKNOWN;
}

int picture_size(const void *bytes, int n, int *w, int *h)
{
    enum picture_kind kind = picture_kind(bytes, n);
    if (!kind)
        return n < 8 ? 0 : -1;
    int known = formats[kind]->size(bytes, n, w, h);
    return known > 0 && (*w <= 0 || *h <= 0) ? -1 : known;
}

/* a * b / c, to the nearest one, but at most WIDEST: a file can say that it has
 * any size. */
static int part(int a, int b, int c)
{
    double v = (double)a * b / c + 0.5;
    return v < WIDEST ? (int)v : WIDEST;
}

void picture_fit(int *w, int *h, int want_w, int want_h, int widest)
{
    int own_w = *w, own_h = *h;
    want_w = min(want_w, WIDEST);
    want_h = min(want_h, WIDEST);
    if (want_w > 0)
        *w = want_w;
    else if (want_h > 0)
        *w = part(own_w, want_h, own_h);
    if (want_h > 0)
        *h = want_h;
    else if (want_w > 0)
        *h = part(own_h, want_w, own_w);
    if (*w > widest) {
        *h = part(*h, widest, *w);
        *w = widest;
    }
    *w = max(*w, 1);
    *h = max(*h, 1);
}

/* ---- for the formats ---------------------------------------------------- */

void *picture_room_raw(struct picture_reader *r, unsigned size)
{
    void *block = r->ended ? 0 : malloc(size);
    if (!block) {
        r->some = 0;
        picture_give_up(r, picture_no_memory);
        return 0;
    }
    r->blocks[r->count++] = block;
    r->memory += size;
    return block;
}

void *picture_room(struct picture_reader *r, unsigned size)
{
    void *block = picture_room_raw(r, size);
    return block ? memset(block, 0, size) : 0;
}

void picture_give_up(struct picture_reader *r, const char *problem)
{
    if (!r->problem)
        r->problem = problem;
    r->ended = 1;
}

/* ---- the reader --------------------------------------------------------- */

struct picture_reader *picture_begin(const void *bytes, int n, int w, int h)
{
    struct picture_reader *r = malloc(sizeof(*r));
    if (!r)
        return 0;
    memset(r, 0, sizeof(*r));
    r->bytes = bytes;
    r->end = r->bytes + n;
    r->want_w = w;
    r->want_h = h;
    r->memory = sizeof(*r);
    int known = picture_size(bytes, n, &r->w, &r->h);
    if (known <= 0)
        picture_give_up(r, known == 0 ? is_cut_off :
                   picture_kind(bytes, n) ? is_damaged : is_unknown);
    else if (r->w > SIDE_MOST || r->h > SIDE_MOST ||
             r->w > DOTS_MOST / r->h || w <= 0 || w > WIDEST || h <= 0 ||
             h > WIDEST)
        picture_give_up(r, is_too_large);
    if (!r->ended) {
        r->format = formats[picture_kind(bytes, n)];
        r->format->begin(r);
    }
    return r;
}

enum picture_state picture_work(struct picture_reader *r)
{
    struct dots *d = &r->dots;
    for (int left = SLICE; left > 0; ) {
        if (dots_waiting(d)) {
            left -= dots_make(d);
        } else if (!r->ended) {
            /* The kernel has to clear new memory, and that takes time, too. */
            unsigned memory = r->memory;
            left -= r->format->step(r);
            left -= (int)((r->memory - memory) / 16);
        } else if (r->some && d->ready < d->y.grid) {
            d->ready = d->y.grid;       /* the rest is white */
        } else {
            return r->some ? PICTURE_DONE : PICTURE_FAILED;
        }
    }
    return PICTURE_BUSY;
}

const char *picture_problem(const struct picture_reader *r)
{
    return r->problem;
}

void picture_take(struct picture_reader *r, struct bitmap *dots)
{
    *dots = r->dots.out;
    r->dots.out.words = 0;
    for (int i = 0; i < r->count; i++)
        if (r->blocks[i] == dots->words)
            r->blocks[i] = 0;
}

void picture_end(struct picture_reader *r)
{
    if (!r)
        return;
    while (r->count)
        free(r->blocks[--r->count]);
    free(r);
}

unsigned picture_memory(const struct picture_reader *r)
{
    return r->memory;
}
