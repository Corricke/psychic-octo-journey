#include "inside.h"

/*
 * GIF. The dots of a picture are packed with a table of strings of them. Each
 * code stands for one, and brings a new one into the table: the string before
 * it with one dot more. The more there are, the longer the codes get, up to 12
 * bits.
 */

#define HEAD   13               /* with the size of all */
#define FRAME  10               /* the head of one picture */
#define CODES  4096

struct gif {
    const unsigned char *at;
    unsigned char bright[256];  /* of each colour */
    int transparent;            /* a colour, or -1 */
    int packed;                 /* the picture has begun */

    /* The picture, within the whole. */
    int left, top, w, h;
    int x, y;                   /* the next dot */
    int round, step;            /* its rows can come in four rounds: every 8th
                                 * one, those halfway between them, ... */

    /* Bits come in blocks of up to 255 bytes. */
    unsigned hold;
    int bits, block;

    int min_size, size;         /* so many bits have dots, and codes now */
    int clear;                  /* this code empties the table, and the one
                                 * after it is the end */
    int next, last;             /* the first code that is free, and the one that
                                 * came last, or -1 */
    unsigned short before[CODES];       /* the string without its last dot */
    unsigned char dot[CODES];   /* and that one, or rather how bright it is */

    /* The string that goes to the rows now, from here to the end. */
    int put;
    unsigned char string[CODES + 1];
};

static int gif_size(const unsigned char *b, int n, int *w, int *h)
{
    if (n < HEAD)
        return 0;
    *w = (int)low16(b + 6);
    *h = (int)low16(b + 8);
    return 1;
}

/* The colours, if the flags say that there are some. */
static void read_colors(struct picture_reader *r, struct gif *g, int flags)
{
    int n = flags & 0x80 ? 2 << (flags & 7) : 0;
    for (int i = 0; i < n && r->end - g->at >= 3; i++, g->at += 3)
        g->bright[i] = brightness(g->at[0], g->at[1], g->at[2]);
}

static void gif_begin(struct picture_reader *r)
{
    struct gif *g = r->own = picture_room(r, sizeof(*g));
    if (!g)
        return;
    g->transparent = -1;
    for (int i = 0; i < 256; i++)       /* if the file has none */
        g->bright[i] = (unsigned char)i;
    g->at = r->bytes + HEAD;
    read_colors(r, g, r->bytes[10]);
}

static void empty_table(struct gif *g)
{
    g->size = g->min_size + 1;
    g->next = g->clear + 2;
    g->last = -1;
}

/* The head of the picture, which begins here. */
static void begin_picture(struct picture_reader *r, struct gif *g)
{
    const unsigned char *b = g->at;
    if (r->end - b < FRAME) {
        picture_give_up(r, is_cut_off);
        return;
    }
    g->left = (int)low16(b);
    g->top = (int)low16(b + 2);
    g->w = (int)low16(b + 4);
    g->h = (int)low16(b + 6);
    g->at += 9;
    read_colors(r, g, b[8]);
    if (g->transparent >= 0)
        g->bright[g->transparent] = 255;
    if (g->at == r->end) {
        picture_give_up(r, is_cut_off);
        return;
    }
    g->min_size = *g->at++;
    if (g->min_size < 1 || g->min_size > 8 || !g->w || !g->h) {
        picture_give_up(r, is_damaged);
        return;
    }
    if (g->w > DOTS_MOST / g->h) {      /* most of it isn't to be seen */
        picture_give_up(r, is_too_large);
        return;
    }
    g->clear = 1 << g->min_size;
    for (int i = 0; i < g->clear; i++)
        g->dot[i] = g->bright[i];
    empty_table(g);
    g->round = b[8] & 0x40 ? 0 : 3;
    g->step = g->round ? 1 : 8;
    g->put = CODES + 1;
    g->packed = 1;

    struct side x = { r->w, 1, r->w }, y = { r->h, 1, r->h };
    if (dots_begin(r, &x, &y, g->step == 1)) {
        dots_from(&r->dots, min(g->top, r->h));
        r->some = 1;
    }
}

/* What comes before the picture: a block that only matters if it says that one
 * colour is transparent. */
static int read_block(struct picture_reader *r, struct gif *g)
{
    int n = (int)(r->end - g->at);
    if (g->block) {                     /* one more part of it */
        if (n < 1 || n <= *g->at) {
            picture_give_up(r, is_cut_off);
            return 1;
        }
        g->block = *g->at;
        g->at += 1 + g->block;
        return 4;
    }
    if (n < 8) {
        picture_give_up(r, n && *g->at == ';' ? is_damaged : is_cut_off);
    } else if (*g->at == ',') {
        g->at++;
        begin_picture(r, g);
        return 1000;
    } else if (*g->at == '!') {
        if (g->at[1] == 0xF9 && g->at[2] == 4)
            g->transparent = g->at[3] & 1 ? g->at[6] : -1;
        g->at += 2;
        g->block = 1;
    } else {
        picture_give_up(r, is_damaged);
    }
    return 4;
}

/* The next code, or -1 if there is none. */
static int next_code(struct picture_reader *r, struct gif *g)
{
    while (g->bits < g->size) {
        if (!g->block && (g->at == r->end || !(g->block = *g->at++)))
            return -1;
        if (g->at == r->end)
            return -1;
        g->hold |= (unsigned)*g->at++ << g->bits;
        g->bits += 8;
        g->block--;
    }
    int code = (int)(g->hold & ((1u << g->size) - 1));
    g->hold >>= g->size;
    g->bits -= g->size;
    return code;
}

/* Some of the string goes to the rows, up to the end of the present one. */
static int put_dots(struct picture_reader *r, struct gif *g)
{
    int n = min(CODES + 1 - g->put, g->w - g->x), x = g->left + g->x;
    int y = g->top + g->y;
    if (y < r->h && x < r->w)
        dots_add(&r->dots, x, 1, g->string + g->put, min(n, r->w - x));
    g->put += n;
    g->x += n;
    if (g->x < g->w)
        return n;
    if (y < r->h)
        dots_row(&r->dots, y);
    g->x = 0;
    g->y += g->step;
    while (g->y >= g->h && g->round < 3) {
        g->y = 4 >> g->round++;         /* 4, 2, 1 */
        g->step = g->y * 2;
    }
    if (g->y >= g->h || (g->step == 1 && g->top + g->y >= r->h))
        r->ended = 1;
    return n + r->dots.x.grid / 2;
}

static int gif_step(struct picture_reader *r)
{
    struct gif *g = r->own;
    if (!g->packed)
        return read_block(r, g);
    if (g->put <= CODES)
        return put_dots(r, g);
    int code = next_code(r, g), now = code;
    if (code == g->clear) {
        empty_table(g);
        return 2;
    }
    if (code == g->clear + 1 || code < 0) {
        picture_give_up(r, is_cut_off);         /* there should be more rows */
        return 1;
    }
    /* The one that is made only now is the last one, and its first dot
     * again. */
    if (code > g->next || (code >= g->clear && g->last < 0)) {
        picture_give_up(r, is_damaged);
        return 1;
    }
    if (code == g->next)
        now = g->last;
    g->put = CODES + 1 - (code == g->next);
    for (; now > g->clear; now = g->before[now])
        g->string[--g->put] = g->dot[now];
    g->string[--g->put] = g->dot[now];
    if (code == g->next)
        g->string[CODES] = g->dot[now];
    if (g->last >= 0 && g->next < CODES) {
        g->before[g->next] = (unsigned short)g->last;
        g->dot[g->next++] = g->dot[now];
        if (g->next == 1 << g->size && g->size < 12)
            g->size++;
    }
    g->last = code;
    return 8 + CODES + 1 - g->put;
}

const struct format gif_format = { gif_size, gif_begin, gif_step };
