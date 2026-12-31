#include "inside.h"

/* .bmp, as Paint writes it, and what others do as long as nothing is packed.
 * All numbers have their lowest byte first. */

#define FILE_HEAD 14            /* before the head that says how large it is */
#define OLD       12            /* the size of that in very old files, */
#define INFO      40            /* and in most others */

#define ONE_TO_ONE 0            /* packed: not at all. */
#define MASKS      3            /* not either, but masks tell where red, green
                                 * and blue are */
#define AT_ONCE 256             /* dots in a step */

struct bmp {
    const unsigned char *rows;
    unsigned pitch;             /* bytes from one row to the next */
    int upside_down;            /* as most are */
    int bits, x, y;
    int alpha;                  /* the fourth byte says how much of a dot can
                                 * be seen */
    unsigned char bright[256];  /* of each colour, if they have numbers */
};

static int bmp_size(const unsigned char *b, int n, int *w, int *h)
{
    if (n < FILE_HEAD + OLD)
        return 0;
    if (low32(b + 14) == OLD) {
        *w = (int)low16(b + 18);
        *h = (int)low16(b + 20);
        return 1;
    }
    unsigned rows = low32(b + 22);      /* negative: the top row is first */
    *w = (int)low32(b + 18);
    *h = (int)(rows >> 31 ? 0 - rows : rows);
    return low32(b + 14) < INFO ? -1 : 1;
}

/* All before the rows. */
static const char *read_head(struct picture_reader *r, struct bmp *p)
{
    const unsigned char *b = r->bytes, *info = b + FILE_HEAD;
    unsigned n = (unsigned)(r->end - b), size = low32(info);
    unsigned start = low32(b + 10), at = FILE_HEAD + size, colors, each = 4;
    if (start > n || size > n - FILE_HEAD || (size != OLD && size < INFO))
        return is_damaged;
    p->bits = (int)low16(info + (size == OLD ? 10 : 14));
    colors = p->bits <= 8 ? 1u << p->bits : 0;
    if (size == OLD) {
        each = 3;
    } else {
        unsigned packed = low32(info + 16), used = low32(info + 32);
        if (packed == MASKS && p->bits == 32) {
            /* They follow the head, or are the first of what it has more. */
            const unsigned char *masks = info + INFO;
            if (n < FILE_HEAD + INFO + 16)
                return is_cut_off;
            if (low32(masks) != 0xFF0000 || low32(masks + 4) != 0xFF00 ||
                low32(masks + 8) != 0xFF)
                return is_unknown;
            p->alpha = size >= INFO + 16 && low32(masks + 12) == 0xFF000000;
        } else if (packed != ONE_TO_ONE) {
            return is_unknown;
        }
        p->upside_down = low32(info + 8) >> 31 == 0;
        if (used && used < colors)
            colors = used;
    }
    if (size == OLD)
        p->upside_down = 1;
    if (p->bits != 1 && p->bits != 4 && p->bits != 8 && p->bits != 24 &&
        p->bits != 32)
        return is_unknown;
    if (start < at)
        return is_damaged;
    for (unsigned i = 0; i < colors && i < (start - at) / each; i++) {
        const unsigned char *c = b + at + i * each;
        p->bright[i] = brightness(c[2], c[1], c[0]);
    }
    p->rows = b + start;
    p->pitch = ((unsigned)r->w * (unsigned)p->bits + 31) / 32 * 4;
    return 0;
}

static void bmp_begin(struct picture_reader *r)
{
    struct bmp *p = r->own = picture_room(r, sizeof(*p));
    struct side x = { r->w, 1, r->w }, y = { r->h, 1, r->h };
    const char *problem = p ? read_head(r, p) : 0;
    if (problem)
        picture_give_up(r, problem);
    else if (p)
        dots_begin(r, &x, &y, 1);
}

/* Some dots of a row. */
static void add_dots(struct picture_reader *r, const struct bmp *p,
                     const unsigned char *row, int n)
{
    unsigned char bright[AT_ONCE];
    for (int i = 0; i < n; i++) {
        int x = p->x + i, at = x * p->bits;     /* the first dot is in the
                                                 * highest bits */
        const unsigned char *c = row + x * (p->bits / 8);
        bright[i] = p->bits >= 24 ? brightness(c[2], c[1], c[0]) :
                    p->bright[row[at / 8] >> (8 - p->bits - at % 8) &
                              ((1 << p->bits) - 1)];
        if (p->alpha)
            bright[i] = on_white(bright[i], c[3]);
    }
    dots_add(&r->dots, p->x, 1, bright, n);
}

static int bmp_step(struct picture_reader *r)
{
    struct bmp *p = r->own;
    int n = min(r->w - p->x, AT_ONCE);
    /* They all can be reached at once, so the order doesn't matter. But if the
     * file is cut off, those at the top are missing in most of them. */
    unsigned y = (unsigned)(p->upside_down ? r->h - 1 - p->y : p->y);
    if (y < (unsigned)(r->end - p->rows) / p->pitch) {
        add_dots(r, p, p->rows + y * p->pitch, n);
        r->some = 1;
    } else {
        r->problem = is_cut_off;
    }
    p->x += n;
    if (p->x == r->w) {
        dots_row(&r->dots, p->y);
        p->x = 0;
        if (++p->y == r->h)
            r->ended = 1;
    }
    return n + 16;
}

const struct format bmp_format = { bmp_size, bmp_begin, bmp_step };
