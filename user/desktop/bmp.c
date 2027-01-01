#include "../picture/inside.h"
#include "bmp.h"

/* The beginning of a file. Older ones have the short form. Numbers have their
 * lowest byte first, like here. */
struct __attribute__((packed)) file_head {
    char kind[2];               /* "BM" */
    unsigned size;
    unsigned reserved;
    unsigned start;             /* where the rows begin */
    unsigned info_size;         /* from here on */
};

struct __attribute__((packed)) info {
    int w, h;                   /* if h is negative, the top row is first */
    unsigned short planes, bits;
    unsigned compression, image_size;
    int per_metre_x, per_metre_y;
    unsigned colors, important;
    unsigned masks[3];          /* only in some files */
    unsigned char more[72];
};
#define INFO 40                 /* the size of most of them, and of ours */
#define OLD  12

struct __attribute__((packed)) old_info {
    unsigned short w, h, planes, bits;
};

#define ONE_TO_ONE 0            /* compression: none */
#define MASKS      3            /* none either, but masks tell where red,
                                 * green and blue are */

const char bmp_too_large[] =
    "is too large. A picture can have 1024 by 1024 dots at most.";
static const char unknown[] = "isn't a picture that Paint can read.";

/* All n bytes, or 0. */
static int get(int fd, void *bytes, unsigned n)
{
    char *to = bytes;
    int got;
    for (; n && (got = read(fd, to, (int)n)) > 0; to += got)
        n -= (unsigned)got;
    return n == 0;
}

static int skip(int fd, unsigned n)
{
    char part[256];
    for (; n > sizeof(part); n -= sizeof(part))
        if (!get(fd, part, sizeof(part)))
            return 0;
    return get(fd, part, n);
}

/* ---- colours ------------------------------------------------------------ */

#define WHITE_COLOR 0xFFFFFF

/* From 0, black, to 255. */
static int how_bright(unsigned color)
{
    return brightness(color >> 16 & 255, color >> 8 & 255, color & 255);
}

/* ---- reading ------------------------------------------------------------ */

/* What the rows are like. */
struct layout {
    int w, h, upside_down;      /* as most are */
    int bits;
    unsigned palette[256];
};

/* All before the rows. Nothing in there can be trusted. */
static const char *read_head(int fd, struct layout *l)
{
    struct file_head head;
    struct info info;
    struct old_info old;
    unsigned at, count = 0, size = 4;           /* of a colour */
    memset(l, 0, sizeof(*l));
    memset(&info, 0, sizeof(info));
    if (!get(fd, &head, sizeof(head)) || memcmp(head.kind, "BM", 2) != 0)
        return unknown;
    at = sizeof(head) - 4 + head.info_size;
    if (head.info_size == OLD) {
        if (!get(fd, &old, sizeof(old)))
            return is_damaged;
        info.w = old.w;
        info.h = old.h;
        info.bits = old.bits;
        size = 3;
    } else if (head.info_size < INFO || head.info_size > sizeof(info) + 4) {
        return unknown;
    } else if (!get(fd, &info, head.info_size - 4)) {
        return is_damaged;
    }
    if (info.compression == MASKS && head.info_size == INFO) {
        if (!get(fd, info.masks, sizeof(info.masks)))
            return is_damaged;
        at += sizeof(info.masks);
    }

    if (info.w <= 0 || info.h == 0)
        return is_damaged;
    if (info.w > CANVAS_MOST || info.h > CANVAS_MOST || info.h < -CANVAS_MOST)
        return bmp_too_large;
    l->w = info.w;
    l->h = info.h < 0 ? -info.h : info.h;
    l->upside_down = info.h > 0;
    l->bits = info.bits;
    if (l->bits != 1 && l->bits != 4 && l->bits != 8 && l->bits != 24 &&
        l->bits != 32)
        return unknown;
    if (info.compression == MASKS
        ? l->bits != 32 || info.masks[0] != 0xFF0000 ||
          info.masks[1] != 0xFF00 || info.masks[2] != 0xFF
        : info.compression != ONE_TO_ONE)
        return unknown;

    if (head.start < at)
        return is_damaged;
    if (l->bits <= 8) {
        count = info.colors ? info.colors : 1u << l->bits;
        count = count > 1u << l->bits ? 1u << l->bits : count;
        if (count > (head.start - at) / size)
            count = (head.start - at) / size;
    }
    for (unsigned i = 0; i < count; i++) {      /* blue is first */
        if (!get(fd, &l->palette[i], size))
            return is_damaged;
        l->palette[i] &= WHITE_COLOR;
    }
    return skip(fd, head.start - at - count * size) ? 0 : is_damaged;
}

/* The colour of a dot in a row of the file. */
static unsigned color_at(const struct layout *l, const unsigned char *row,
                         int x)
{
    if (l->bits >= 24) {
        const unsigned char *c = row + x * (l->bits / 8);
        return (unsigned)(c[2] << 16 | c[1] << 8 | c[0]);
    }
    int at = x * l->bits;               /* the first dot in the highest bits */
    return l->palette[row[at / 8] >> (8 - l->bits - at % 8) &
                      ((1 << l->bits) - 1)];
}

/* All rows, one after the other. */
static const char *read_rows(int fd, struct picture_reader *r,
                             const struct layout *l, int *exact)
{
    unsigned char *row = picture_room(r, CANVAS_MOST * 4);
    unsigned char *bright = picture_room(r, CANVAS_MOST);
    struct side x = { l->w, 1, l->w }, y = { l->h, 1, l->h };
    r->want_w = l->w;
    r->want_h = l->h;
    if (!row || !bright || !dots_begin(r, &x, &y, 1))
        return picture_no_memory;
    /* With two colours, the darker one is black, whatever they are. */
    int two = l->bits == 1 && l->palette[0] != l->palette[1];
    int dark = how_bright(l->palette[1]) < how_bright(l->palette[0]);
    for (int i = 0; i < l->h; i++) {
        if (!get(fd, row, (unsigned)WORDS(l->w * l->bits) * 4))
            return is_damaged;
        for (int k = 0; k < l->w; k++) {
            unsigned color = color_at(l, row, k);
            if (color && color != WHITE_COLOR)
                *exact = 0;
            bright[k] = (unsigned char)(two && color == l->palette[dark] ? 0 :
                                        two ? 255 : how_bright(color));
        }
        dots_add(&r->dots, 0, 1, bright, l->w);
        dots_row(&r->dots, i);
        if (i == l->h - 1)
            r->dots.ready = l->h;       /* a small one waits for all of it */
        while (dots_waiting(&r->dots))
            dots_make(&r->dots);
    }
    return 0;
}

static void turn_over(const struct bitmap *b)
{
    int n = WORDS(b->w);
    for (unsigned *top = b->words, *low = top + (b->h - 1) * n; top < low;
         low -= 2 * n)
        for (int i = 0; i < n; i++, top++, low++) {
            unsigned word = *top;
            *top = *low;
            *low = word;
        }
}

/* The dots come out as those of a picture in Web. Only, this has never more of
 * the file in memory than a row: a large one has 4 MB. */
const char *bmp_read(int fd, struct bitmap *b, int *exact)
{
    static struct layout l;
    const char *problem = read_head(fd, &l);
    *exact = 1;
    if (problem)
        return problem;
    struct picture_reader *r = malloc(sizeof(*r));
    if (!r)
        return picture_no_memory;
    memset(r, 0, sizeof(*r));
    problem = read_rows(fd, r, &l, exact);
    if (!problem)
        picture_take(r, b);
    picture_end(r);
    if (!problem && l.upside_down)
        turn_over(b);
    return problem;
}

/* ---- writing ------------------------------------------------------------ */

int bmp_write(int fd, const struct bitmap *b)
{
    static const unsigned colors[2] = { 0, WHITE_COLOR };
    int n = WORDS(b->w);
    unsigned row[WORDS(CANVAS_MOST)], size = (unsigned)(n * b->h) * 4;
    struct file_head head = { { 'B', 'M' }, 0, 0, 0, INFO };
    struct info info = {
        .w = b->w, .h = b->h, .planes = 1, .bits = 1, .image_size = size,
        .per_metre_x = 2835, .per_metre_y = 2835, .colors = 2,
    };
    head.start = sizeof(head) - 4 + INFO + sizeof(colors);
    head.size = head.start + size;
    if (write(fd, &head, sizeof(head)) != sizeof(head) ||
        write(fd, &info, INFO - 4) != INFO - 4 ||
        write(fd, colors, sizeof(colors)) != sizeof(colors))
        return 0;
    /* A row there is like one here, but the lowest is first, and 0 is black:
     * some programs take that for granted. */
    for (int y = b->h - 1; y >= 0; y--) {
        for (int i = 0; i < n; i++)
            row[i] = ~b->words[y * n + i];
        if (b->w % 32)
            row[n - 1] &= ~__builtin_bswap32(0xFFFFFFFF >> b->w % 32);
        if (write(fd, row, 4 * n) != 4 * n)
            return 0;
    }
    return 1;
}
