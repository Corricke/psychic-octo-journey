#include "inside.h"
#include "inflate.h"

/*
 * PNG: chunks with a name and a length. Some of them together have the packed
 * rows, in which each byte is only the difference to its neighbours. An
 * interlaced one consists of seven smaller pictures, each with some of the
 * dots.
 */

#define SIGNATURE 8
#define AT_ONCE   1024          /* bytes that are unpacked in a step */
#define DOTS      256           /* dots that go to the grid at a time */
#define EACH      8             /* a dot has so many bytes at most */

enum { PALETTE = 1, COLOR = 2, ALPHA = 4 };     /* bits of the kind */

struct png {
    const unsigned char *chunk; /* the next one */
    int empty;                  /* so many had nothing in them */
    int depth, kind;
    int each, bits;             /* bytes and bits of a dot */
    unsigned char bright[256];  /* of each value, if a dot has 8 bits or less */
    int hides;                  /* else this very colour can be transparent */
    unsigned char hidden[EACH];

    int interlaced, pass;       /* the next one */
    int x0, dx, y, dy, w;       /* the dots of this one */
    int filter;                 /* how this row was made, or -1 if that comes
                                 * next */
    int got, row_bytes;         /* so many bytes of the row are there, */
    int x;                      /* and so many of its dots have been used */
    unsigned char *row, *above; /* with a white space in front of them */

    const unsigned char *bytes; /* that have been unpacked, but not used */
    int n;
    struct inflate z;
};

static int png_size(const unsigned char *b, int n, int *w, int *h)
{
    if (n < SIGNATURE + 16)
        return 0;
    *w = (int)high32(b + 16);
    *h = (int)high32(b + 20);
    return memcmp(b + 12, "IHDR", 4) == 0 ? 1 : -1;
}

static void png_begin(struct picture_reader *r)
{
    static const int depths[] = {       /* bit by bit, for each kind */
        1 | 2 | 4 | 8 | 16, 0, 8 | 16, 1 | 2 | 4 | 8, 8 | 16, 0, 8 | 16
    };
    static const int values[] = { 1, 0, 3, 1, 2, 0, 4 };
    const unsigned char *b = r->bytes;
    struct png *p = r->own = picture_room(r, sizeof(*p));
    if (!p)
        return;
    if (r->end - b < SIGNATURE + 25) {
        picture_give_up(r, is_cut_off);
        return;
    }
    p->depth = b[24];
    p->kind = b[25];
    p->interlaced = b[28];
    if (p->kind > 6 || !(depths[p->kind] & p->depth) ||
        p->depth & (p->depth - 1) || b[26] || b[27] || p->interlaced > 1) {
        picture_give_up(r, is_damaged);
        return;
    }
    p->bits = p->depth * values[p->kind];
    p->each = (p->bits + 7) / 8;
    p->chunk = b + SIGNATURE;
    for (int i = 0; p->depth <= 8 && i < 1 << p->depth; i++)
        p->bright[i] = p->kind & PALETTE ? 0 :
                       (unsigned char)(i * 255 / ((1 << p->depth) - 1));
}

/* ---- chunks ------------------------------------------------------------- */

/* Take the next chunk, if it has this name: where its bytes are, and how many
 * of them are there. */
static const unsigned char *take_chunk(const struct picture_reader *r,
                                       struct png *p, const char *name, int *n)
{
    const unsigned char *b = p->chunk;
    if (r->end - b < 8 || memcmp(b + 4, name, 4) != 0)
        return 0;
    unsigned size = high32(b), there = (unsigned)(r->end - b) - 8;
    *n = (int)(size < there ? size : there);
    p->chunk = size + 4 < there && size < there ? b + size + 12 : r->end;
    return b + 8;
}

/* For inflate: the rows go on in the next chunk. Hardly any file has one that is
 * empty. */
static int more(struct inflate *z)
{
    struct picture_reader *r = z->data;
    struct png *p = r->own;
    int n = 0;
    while (!n) {
        const unsigned char *b = take_chunk(r, p, "IDAT", &n);
        if (!b || (!n && ++p->empty > 1000))
            return 0;
        z->at = b;
        z->end = b + n;
    }
    return 1;
}

/* Which colours can be seen through, and how much. */
static void read_alpha(struct png *p, const unsigned char *b, int n)
{
    int values = p->kind & COLOR ? 3 : 1;
    if (p->kind == (COLOR | PALETTE)) {
        for (int i = 0; i < min(n, 256); i++)
            p->bright[i] = on_white(p->bright[i], b[i]);
    } else if (!(p->kind & ALPHA) && n >= 2 * values) {
        p->hides = p->bits > 8;
        if (!p->hides)
            p->bright[b[1]] = 255;
        for (int i = 0; i < p->each && p->hides; i++)
            p->hidden[i] = b[p->depth == 16 ? i : 2 * i + 1];
    }
}

/* From one pass to the next that has any dots. */
static void next_pass(struct picture_reader *r, struct png *p)
{
    static const unsigned char passes[7][4] = {         /* x0, y0, dx, dy */
        { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 }, { 2, 0, 4, 4 },
        { 0, 2, 2, 4 }, { 1, 0, 2, 2 }, { 0, 1, 1, 2 }
    };
    if (!p->interlaced) {
        p->dx = p->dy = 1;
        p->w = r->w;
        r->ended = p->pass++;
    }
    while (p->interlaced) {
        if (p->pass == 7) {
            r->ended = 1;
            return;
        }
        const unsigned char *pass = passes[p->pass++];
        p->x0 = pass[0];
        p->y = pass[1];
        p->dx = pass[2];
        p->dy = pass[3];
        p->w = (r->w - p->x0 + p->dx - 1) / p->dx;
        if (p->w > 0 && p->y < r->h)
            break;
    }
    p->row_bytes = (p->w * p->bits + 7) / 8;
    memset(p->above, 0, (unsigned)p->row_bytes);
}

/* One of those before the rows. */
static int read_chunk(struct picture_reader *r, struct png *p)
{
    const unsigned char *b;
    int n;
    if ((b = take_chunk(r, p, "PLTE", &n))) {
        for (int i = 0; i < 256 && i * 3 + 2 < n; i++, b += 3)
            if (p->kind & PALETTE)
                p->bright[i] = brightness(b[0], b[1], b[2]);
    } else if ((b = take_chunk(r, p, "tRNS", &n))) {
        read_alpha(p, b, n);
    } else if (r->end - p->chunk >= 8 &&
               memcmp(p->chunk + 4, "IDAT", 4) == 0) {
        struct side x = { r->w, 1, r->w }, y = { r->h, 1, r->h };
        unsigned size = (unsigned)(r->w * p->bits + 7) / 8 + EACH;
        p->row = picture_room(r, size);
        p->above = picture_room(r, size);
        if (!dots_begin(r, &x, &y, !p->interlaced))
            return 1;
        p->row += EACH;
        p->above += EACH;
        p->filter = -1;
        p->z.more = more;
        p->z.data = r;
        next_pass(r, p);
    } else if (r->end - p->chunk < 8) {
        picture_give_up(r, is_cut_off);
    } else {
        take_chunk(r, p, (const char *)p->chunk + 4, &n);
    }
    return 500;
}

/* ---- rows --------------------------------------------------------------- */

/* The one of the three that is closest to a + b - c. */
static unsigned closest(int a, int b, int c)
{
    int to_a = b - c, to_b = a - c, to_c = to_a + to_b;
    to_a = to_a < 0 ? -to_a : to_a;
    to_b = to_b < 0 ? -to_b : to_b;
    to_c = to_c < 0 ? -to_c : to_c;
    return (unsigned)(to_a <= to_b && to_a <= to_c ? a : to_b <= to_c ? b : c);
}

/* Bytes of the row, from what they differ from those before or above. */
static void add_bytes(struct png *p, const unsigned char *b, int n)
{
    unsigned char *row = p->row + p->got;
    const unsigned char *left = row - p->each, *above = p->above + p->got;
    const unsigned char *corner = above - p->each;
    p->got += n;
    for (int i = 0; i < n; i++) {
        unsigned v = b[i];
        switch (p->filter) {
        case 1: v += left[i]; break;
        case 2: v += above[i]; break;
        case 3: v += (unsigned)(left[i] + above[i]) / 2; break;
        case 4: v += closest(left[i], above[i], corner[i]); break;
        }
        row[i] = (unsigned char)v;
    }
}

/* How bright some dots of the row are. */
static void make_bright(const struct png *p, unsigned char *to, int n)
{
    const unsigned char *b = p->row + p->x * p->each;
    int value = p->depth / 8;           /* bytes */
    if (p->bits == 8) {
        while (n--)
            *to++ = p->bright[*b++];
    } else if (p->bits < 8) {
        for (int at = p->x * p->bits; n--; at += p->bits)
            *to++ = p->bright[p->row[at / 8] >> (8 - p->bits - at % 8) &
                              ((1 << p->bits) - 1)];
    } else {
        for (; n--; b += p->each) {
            unsigned v = p->kind & COLOR ?
                         brightness(b[0], b[value], b[2 * value]) : b[0];
            if (p->kind & ALPHA)
                v = on_white(v, b[p->each - value]);
            else if (p->hides && memcmp(b, p->hidden, (size_t)p->each) == 0)
                v = 255;
            *to++ = (unsigned char)v;
        }
    }
}

static int png_step(struct picture_reader *r)
{
    struct png *p = r->own;
    if (!p->z.more)
        return read_chunk(r, p);
    if (!p->n) {
        p->bytes = inflate(&p->z, AT_ONCE, &p->n);
        if (!p->n && p->z.state >= Z_ENDED)
            picture_give_up(r, p->z.state == Z_WRONG ? is_damaged : is_cut_off);
        return p->n + p->z.work + 10;
    }
    if (p->filter < 0) {
        p->filter = *p->bytes++;
        p->n--;
        if (p->filter > 4)
            picture_give_up(r, is_damaged);
        return 4;
    }

    int n = min(p->n, p->row_bytes - p->got), from = p->x;
    add_bytes(p, p->bytes, n);
    p->bytes += n;
    p->n -= n;
    int there = min(p->got * 8 / p->bits, p->w);
    while (p->x < there) {
        unsigned char bright[DOTS];
        int dots = min(there - p->x, DOTS);
        make_bright(p, bright, dots);
        dots_add(&r->dots, p->x0 + p->x * p->dx, p->dx, bright, dots);
        p->x += dots;
    }
    n += there - from;
    if (p->got == p->row_bytes) {
        unsigned char *row = p->row;
        dots_row(&r->dots, p->y);
        r->some = 1;
        n += r->dots.x.grid / 2;
        p->row = p->above;
        p->above = row;
        p->filter = -1;
        p->got = p->x = 0;
        p->y += p->dy;
        if (p->y >= r->h)
            next_pass(r, p);
    }
    return n + 10;
}

const struct format png_format = { png_size, png_begin, png_step };
