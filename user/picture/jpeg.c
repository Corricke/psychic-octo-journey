#include "inside.h"

/*
 * JPEG. A picture is cut into blocks of 8 x 8 dots, and each of them is the sum
 * of 64 waves: the first is the same grey everywhere, the others are finer and
 * finer. The file says how much there is of each. Colours are apart from the
 * brightness, which is all that is used here.
 *
 * When the picture gets smaller, the finest waves don't matter: then a block
 * becomes only 4 x 4, 2 x 2 or 1 dot, which needs as many waves.
 *
 * Baseline: the blocks come one after the other, and with a whole row of them
 * there are 8 rows of dots. Progressive: every block comes several times, with
 * more waves or with more precise ones. So those that matter are kept for all
 * blocks, and become dots at the end.
 */

#define PARTS     3             /* brightness and two for the colour */
#define SCANS     50            /* nobody needs more, but they take time */
#define SEARCH    4096          /* bytes that are searched in a step */
#define DOTS      1024          /* that go to the grid in a step */
#define EMPTIED   2048          /* waves that become 0 in a step */
#define FAST_BITS 9
#define ONE_BITS  12            /* 1.0 in the table of waves */
#define MOST      4095          /* no wave is as high */

struct code {
    unsigned short fast[1 << FAST_BITS];        /* symbol * 32 + bits, or 0 */
    unsigned limit[17];         /* the codes with so many bits are below this
                                 * one, when they are filled up to 16 */
    int first[17];              /* the place of the first one's symbol, less
                                 * the code */
    unsigned char symbol[256];
};

struct part {
    int id, h, v;               /* a group has h x v blocks of it */
    int table;                  /* what its waves are multiplied with */
    int grey;                   /* the first wave of the last block */
    int first, others;          /* the codes for the waves, in this scan */
};

struct jpeg {
    const unsigned char *at;
    enum { MARKERS, EMPTY, SCAN, WAVES, ROWS } state;

    int kind;                   /* 0xC2: progressive. 0: not known yet */
    struct part part[PARTS];
    int parts, most_h, most_v;
    int main;                   /* the one with the brightness */
    int colors;                 /* its parts are red, green and blue: then green
                                 * has to do */
    unsigned short tables[4][64];
    struct code codes[2][4];
    int restart;                /* so many groups between two places from where
                                 * one can go on when there was a mistake */

    /* What a block becomes. */
    int size;                   /* 8, 4, 2 or 1. 0: not known yet */
    int wave[8][8];             /* how high each wave is at each dot */
    signed char place[64];      /* where each wave of the file is in the block,
                                 * or -1 if it doesn't matter */
    unsigned short table[64];

    /* The blocks of the main part. */
    int across, down;           /* so many are to be seen, */
    int pitch, blocks;          /* and so many are in a row, and in all */
    short *waves;               /* all of them, if it is progressive, */
    unsigned (*seen)[2];        /* with a bit for each wave that isn't 0, unless
                                 * the size is less than 4 */
    unsigned char *strip;       /* some rows of dots, */
    int row, x, y;              /* and how far they have been used: y is the
                                 * row in the picture */
    int block;                  /* the next one to be emptied, or later to
                                 * become dots */

    /* The scan that is being read. */
    int scans, count;           /* it has so many parts: */
    int which[PARTS];
    int from, to;               /* it has these waves, */
    int again, shift;           /* or one more bit of them. So many bits are
                                 * still missing after that */
    int group_x, group_y, groups_across, groups_down;
    int left;                   /* groups up to the next of those places */
    int lost;                   /* until then nothing makes sense */
    int empty;                  /* so many blocks have no more waves */
    unsigned hold;              /* bits that have been taken from the file, */
    int bits, missing;          /* and so many of them weren't there */
};

/* ---- the size ----------------------------------------------------------- */

static int is_frame(int marker)
{
    return marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 &&
           marker != 0xC8 && marker != 0xCC;
}

/* It stands alone, without a length and more bytes. */
static int is_alone(int marker)
{
    return marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8);
}

static int jpeg_size(const unsigned char *b, int n, int *w, int *h)
{
    int at = 2;
    /* Nobody has more than some dozens of things before the size. */
    for (int i = 0; i < 1000; i++) {
        if (n - at < 9)
            return 0;
        int marker = b[at + 1];
        if (b[at] != 0xFF || marker == 0xFF) {
            at++;
        } else if (is_frame(marker)) {
            *h = (int)high16(b + at + 5);
            *w = (int)high16(b + at + 7);
            return 1;
        } else if (is_alone(marker)) {
            at += 2;
        } else if (marker == 0xD9 || marker == 0xDA) {
            return -1;
        } else {
            at += 2 + (int)high16(b + at + 2);
        }
    }
    return -1;
}

static void jpeg_begin(struct picture_reader *r)
{
    struct jpeg *j = r->own = picture_room(r, sizeof(*j));
    if (j)
        j->at = r->bytes + 2;
}

/* ---- bits and codes ----------------------------------------------------- */

/* At least so many bits in hold, up to 16. They end at the next marker, and
 * then they are 0. */
static void need(struct picture_reader *r, struct jpeg *j, int n)
{
    if (j->bits >= n)
        return;
    while (j->bits <= 24) {
        unsigned byte = 0;
        if (j->at < r->end && *j->at != 0xFF) {
            byte = *j->at++;
        } else if (r->end - j->at >= 2 && j->at[1] == 0) {
            byte = 0xFF;                /* a 0 says that it isn't a marker */
            j->at += 2;
        } else {
            j->missing += 8;
        }
        j->hold = j->hold << 8 | byte;
        j->bits += 8;
    }
}

static int take_bits(struct picture_reader *r, struct jpeg *j, int n)
{
    need(r, j, n);
    j->bits -= n;
    return (int)(j->hold >> j->bits & ((1u << n) - 1));
}

/* A number with so many bits: those that begin with a 0 are negative. */
static int take_number(struct picture_reader *r, struct jpeg *j, int n)
{
    int v = n ? take_bits(r, j, n) : 0;
    return n && !(v >> (n - 1)) ? v - (1 << n) + 1 : v;
}

/* 0 if there can't be such a code. */
static int make_code(struct code *c, const unsigned char *count,
                     const unsigned char *symbols)
{
    unsigned code = 0;
    int n = 0;
    memset(c, 0, sizeof(*c));
    for (int bits = 1; bits <= 16; bits++) {
        c->first[bits] = n - (int)code;
        for (int i = 0; i < count[bits - 1]; i++, n++, code++) {
            if (n >= 256 || code >= 1u << bits)
                return 0;
            c->symbol[n] = symbols[n];
            if (bits <= FAST_BITS)
                for (unsigned k = 0; k < 1u << (FAST_BITS - bits); k++)
                    c->fast[(code << (FAST_BITS - bits)) + k] =
                        (unsigned short)(symbols[n] * 32 + bits);
        }
        c->limit[bits] = code << (16 - bits);
        code *= 2;
    }
    return 1;
}

/* The next symbol, or -1. */
static int next_symbol(struct picture_reader *r, struct jpeg *j,
                       const struct code *c)
{
    need(r, j, 16);
    unsigned next = j->hold >> (j->bits - 16) & 0xFFFF;
    unsigned found = c->fast[next >> (16 - FAST_BITS)];
    if (found) {
        j->bits -= found % 32;
        return (int)(found / 32);
    }
    for (int bits = FAST_BITS + 1; bits <= 16; bits++)
        if (next < c->limit[bits]) {
            j->bits -= bits;
            return c->symbol[(int)(next >> (16 - bits)) + c->first[bits]];
        }
    return -1;
}

/* ---- from waves to dots ------------------------------------------------- */

static const unsigned char order[64] = {        /* of the waves in the file */
     0,  1,  8, 16,  9,  2,  3, 10, 17, 24, 32, 25, 18, 11,  4,  5,
    12, 19, 26, 33, 40, 48, 41, 34, 27, 20, 13,  6,  7, 14, 21, 28,
    35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23, 30, 37, 44, 51,
    58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63
};

/* The waves for blocks that become `size` dots wide. */
static void make_waves(struct jpeg *j, int size)
{
    /* cos(i * pi / 16), half as high as the waves are; the first one is a
     * little lower. */
    static const short cosine[9] = {
        2048, 2009, 1892, 1703, 1448, 1138, 784, 400, 0
    };
    int each = 8 / size;
    j->size = size;
    for (int wave = 0; wave < size; wave++)
        for (int dot = 0; dot < size; dot++) {
            int sum = 0;                /* the mean of the dots in the block
                                         * that become one */
            for (int i = dot * each; i < (dot + 1) * each; i++) {
                int at = (2 * i + 1) * wave % 32;
                at = at > 16 ? 32 - at : at;
                sum += !wave ? cosine[4] :
                       at > 8 ? -cosine[16 - at] : cosine[at];
            }
            j->wave[wave][dot] = sum / each;
        }
    for (int i = 0; i < 64; i++) {
        int x = order[i] % 8, y = order[i] / 8;
        j->place[i] = (signed char)(x < size && y < size ? y * size + x : -1);
    }
}

/* A block of size x size waves becomes as many dots. */
static void make_dots(const struct jpeg *j, const int *waves, unsigned char *to)
{
    int half[64], n = j->size;
    if (n == 1) {
        half[0] = ((waves[0] + 4) >> 3) + 128;
        *to = (unsigned char)limit(half[0], 0, 255);
        return;
    }
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            int sum = 1 << (ONE_BITS - 4);
            for (int i = 0; i < n; i++)
                sum += j->wave[i][x] * waves[y * n + i];
            half[y * n + x] = sum >> (ONE_BITS - 3);
        }
    for (int y = 0; y < n; y++, to += j->pitch * n)
        for (int x = 0; x < n; x++) {
            int sum = (128 << (ONE_BITS + 3)) + (1 << (ONE_BITS + 2));
            for (int i = 0; i < n; i++)
                sum += j->wave[i][y] * half[i * n + x];
            to[x] = (unsigned char)limit(sum >> (ONE_BITS + 3), 0, 255);
        }
}

/* How much work that is. */
static int effort(const struct jpeg *j)
{
    return j->size * j->size * j->size / 4;
}

static int times(int wave, int table)
{
    return limit(wave * table, -MOST, MOST);
}

/* ---- blocks ------------------------------------------------------------- */

/* The next block of a baseline file. waves is null if it doesn't matter. 0 if
 * something is wrong. */
static int read_block(struct picture_reader *r, struct jpeg *j, struct part *p,
                      int *waves)
{
    int symbol = next_symbol(r, j, &j->codes[0][p->first]);
    if (symbol < 0 || symbol > 15)
        return 0;
    p->grey = (short)(p->grey + take_number(r, j, symbol));
    if (waves)
        waves[0] = times(p->grey, j->table[0]);
    for (int i = 1; i < 64; i++) {
        symbol = next_symbol(r, j, &j->codes[1][p->others]);
        if (symbol < 0)
            return 0;
        if (symbol % 16 == 0 && symbol != 0xF0)
            break;
        i += symbol / 16;               /* so many are 0 */
        if (i > 63)
            return 0;
        int v = take_number(r, j, symbol % 16);
        if (waves && j->place[i] >= 0)
            waves[j->place[i]] = times(v, j->table[i]);
    }
    return 1;
}

/* The first wave of a block in a progressive file. */
static int read_first(struct picture_reader *r, struct jpeg *j, struct part *p,
                      short *waves)
{
    if (j->again) {
        int bit = take_bits(r, j, 1);
        if (waves)
            waves[0] = (short)(waves[0] | bit << j->shift);
        return 1;
    }
    int symbol = next_symbol(r, j, &j->codes[0][p->first]);
    if (symbol < 0 || symbol > 15)
        return 0;
    p->grey = (short)(p->grey + take_number(r, j, symbol));
    if (waves)
        waves[0] = (short)(p->grey * (1 << j->shift));
    return 1;
}

/* One more bit of the waves that are there already, from this one on, up to the
 * n-th one that isn't. Returns where that is. */
static int read_again(struct picture_reader *r, struct jpeg *j, int block,
                      int from, int n)
{
    short *waves = j->waves + block * j->size * j->size;
    for (int i = from; i <= j->to; i++) {
        if (!(j->seen[block][i / 32] >> i % 32 & 1)) {
            if (n-- == 0)
                return i;
        } else if (take_bits(r, j, 1) && j->place[i] >= 0) {
            short *wave = waves + j->place[i];
            *wave = (short)(*wave + (*wave < 0 ? -1 : 1) * (1 << j->shift));
        }
    }
    return j->to + 1;
}

/* The other waves of a block in a progressive file. */
static int read_others(struct picture_reader *r, struct jpeg *j,
                       const struct part *p, int block)
{
    short *waves = j->waves + block * j->size * j->size;
    if (j->empty) {
        j->empty--;
        if (j->again)
            read_again(r, j, block, j->from, 64);
        return 1;
    }
    for (int i = j->from; i <= j->to; i++) {
        int symbol = next_symbol(r, j, &j->codes[1][p->others]), v = 0;
        int zeros = symbol / 16;
        if (symbol < 0)
            return 0;
        if (symbol % 16) {
            v = take_number(r, j, j->again ? 1 : symbol % 16);
        } else if (zeros < 15) {        /* this block and some more */
            j->empty = (1 << zeros) + take_bits(r, j, zeros) - 1;
            if (j->again)
                read_again(r, j, block, i, 64);
            break;
        }
        i = j->again ? read_again(r, j, block, i, zeros) : i + zeros;
        if (i > j->to)
            return !v;
        if (v) {
            if (j->seen)
                j->seen[block][i / 32] |= 1u << i % 32;
            if (j->place[i] >= 0)
                waves[j->place[i]] = (short)(v * (1 << j->shift));
        }
    }
    return 1;
}

/* ---- scans -------------------------------------------------------------- */

/* The blocks that belong together at this place: some of each part, or one if
 * there is only one part. 0 if something is wrong. */
static int read_group(struct picture_reader *r, struct jpeg *j)
{
    for (int i = 0; i < j->count; i++) {
        struct part *p = &j->part[j->which[i]];
        int h = j->count > 1 ? p->h : 1, v = j->count > 1 ? p->v : 1;
        for (int k = 0; k < h * v; k++) {
            int x = j->group_x * h + k % h, y = k / h, good;
            int block = (j->group_y * v + y) * j->pitch + x;
            int is_main = j->which[i] == j->main;
            if (j->kind != 0xC2) {
                int waves[64];
                memset(waves, 0, (unsigned)(j->size * j->size) * sizeof(int));
                good = read_block(r, j, p, is_main ? waves : 0);
                if (is_main)
                    make_dots(j, waves, j->strip +
                              (y * j->size * j->pitch + x) * j->size);
            } else if (j->from == 0) {
                good = read_first(r, j, p, is_main ? j->waves + block *
                                  j->size * j->size : 0);
            } else {
                good = read_others(r, j, p, block);
            }
            if (!good)
                return 0;
        }
    }
    return 1;
}

/* A mistake: go on where that is possible again. */
static void lose(struct picture_reader *r, struct jpeg *j)
{
    j->lost = 1;
    if (!r->problem)
        r->problem = j->missing > j->bits ? is_cut_off : is_damaged;
}

/* What comes now doesn't depend on what was before. */
static void begin_part(struct jpeg *j)
{
    for (int i = 0; i < PARTS; i++)
        j->part[i].grey = 0;
    j->hold = 0;
    j->bits = j->missing = j->empty = j->lost = 0;
    j->left = j->restart ? j->restart : -1;
}

/* To the next marker: 1 if it is there. */
static int find_marker(struct picture_reader *r, struct jpeg *j)
{
    for (int i = 0; i < SEARCH && r->end - j->at >= 2; i++, j->at++)
        if (j->at[0] == 0xFF && j->at[1] != 0 && j->at[1] != 0xFF)
            return 1;
    return 0;
}

static int scan_step(struct picture_reader *r, struct jpeg *j)
{
    const unsigned char *before = j->at;
    if (!j->left) {
        int found = find_marker(r, j);
        if (!found && r->end - j->at >= 2)
            return SEARCH / 4;
        begin_part(j);
        if (found && j->at[1] >= 0xD0 && j->at[1] <= 0xD7) {
            j->at += 2;
        } else {
            lose(r, j);                 /* the scan ends too early */
            j->left = -1;
        }
    }
    if (!j->lost && (!read_group(r, j) || j->missing > j->bits))
        lose(r, j);
    r->some |= !j->lost;
    j->left--;
    if (++j->group_x == j->groups_across) {
        j->group_x = 0;
        j->group_y++;
        if (j->kind != 0xC2)
            j->state = ROWS;
        else if (j->group_y == j->groups_down)
            j->state = MARKERS;
    }
    return 40 + (int)(j->at - before) * 5 + (j->kind == 0xC2 ? 0 : effort(j) *
           (j->count > 1 ? j->part[j->main].h * j->part[j->main].v : 1));
}

/* ---- what comes before a scan ------------------------------------------- */

static int over(int a, int b)           /* a / b, and one more for a rest */
{
    return (a + b - 1) / b;
}

/* Everything that depends on the size, before the first scan that matters. 0
 * if there isn't enough memory. */
static int begin_blocks(struct picture_reader *r, struct jpeg *j)
{
    const struct part *p = &j->part[j->main];
    struct side x = { 0, 0, r->w * p->h }, y = { 0, 0, r->h * p->v };
    int size = 1;
    for (;; size *= 2) {                /* as small as possible */
        x.step = 8 / size * j->most_h;
        y.step = 8 / size * j->most_v;
        x.dots = over(x.size, x.step);
        y.dots = over(y.size, y.step);
        if (size == 8 || (x.dots >= r->want_w && y.dots >= r->want_h))
            break;
    }
    make_waves(j, size);
    memcpy(j->table, j->tables[p->table], sizeof(j->table));
    j->across = over(x.size, 8 * j->most_h);
    j->down = over(y.size, 8 * j->most_v);
    j->pitch = over(r->w, 8 * j->most_h) * p->h;

    unsigned blocks = (unsigned)(j->pitch * over(r->h, 8 * j->most_v) * p->v);
    unsigned each = (unsigned)(size * size), rows = 1;
    if (j->kind != 0xC2) {
        rows = (unsigned)p->v;
    } else {
        j->blocks = (int)blocks;
        j->waves = picture_room_raw(r, blocks * each * sizeof(j->waves[0]));
    }
    j->strip = picture_room(r, (unsigned)j->pitch * rows * each);
    if (j->strip)
        memset(j->strip, 255, (unsigned)j->pitch * rows * each);
    return dots_begin(r, &x, &y, 1);
}

/* The head of a scan. One that makes no sense, or that doesn't matter, is left
 * out: its bytes are skipped on the way to the next marker. */
static void begin_scan(struct picture_reader *r, struct jpeg *j,
                       const unsigned char *b, int n)
{
    int blocks = 0, matters = 0;
    j->count = *b;
    if (!j->kind || j->count < 1 || j->count > j->parts || n < 4 + 2 * j->count)
        return;
    for (int i = 0; i < j->count; i++) {
        int which = 0;
        while (which < j->parts && j->part[which].id != b[1 + 2 * i])
            which++;
        if (which == j->parts)
            return;
        struct part *p = &j->part[which];
        j->which[i] = which;
        p->first = b[2 + 2 * i] >> 4 & 3;
        p->others = b[2 + 2 * i] & 3;
        blocks += j->count > 1 ? p->h * p->v : 1;
        matters |= which == j->main;
    }
    b += 1 + 2 * j->count;
    j->from = b[0];
    j->to = b[1];
    j->again = b[2] >> 4;
    j->shift = b[2] & 15;
    if (blocks > 10 || !matters)
        return;
    if (j->kind == 0xC2 && (j->to > 63 || j->from > j->to || j->shift > 13 ||
                            (j->from ? j->count > 1 : j->to)))
        return;
    if (j->scans++ == SCANS || (!j->size && !begin_blocks(r, j)))
        return;
    /* When four dots or more become one, a few waves are left, and their last
     * bits can't be seen. To get at them would take twice as much memory: which
     * bits there are depends on all the other waves. */
    if (j->kind == 0xC2 && j->from && j->size <= 2 &&
        (j->size == 1 || j->from > 4 || j->again))
        return;
    int alone = j->count == 1;
    const struct part *p = &j->part[j->main];
    j->groups_across = alone ? j->across : j->pitch / p->h;
    j->groups_down = alone ? j->down : over(r->h, 8 * j->most_v);
    j->group_x = j->group_y = 0;
    begin_part(j);
    j->state = j->block < j->blocks ? EMPTY : SCAN;
}

/* All that memory takes a while. A block that never comes is white. */
static int empty_step(struct picture_reader *r, struct jpeg *j)
{
    if (j->size > 2 && !j->seen) {
        j->seen = picture_room_raw(r, (unsigned)j->blocks * sizeof(j->seen[0]));
        return 1;
    }
    int n = j->size * j->size, end = min(j->block + EMPTIED / n, j->blocks);
    short white = (short)(j->table[0] ? over(127 * 8, j->table[0]) : 0);
    memset(j->waves + j->block * n, 0,
           (unsigned)((end - j->block) * n) * sizeof(j->waves[0]));
    if (j->seen)
        memset(j->seen + j->block, 0,
               (unsigned)(end - j->block) * sizeof(j->seen[0]));
    for (; j->block < end; j->block++)
        j->waves[j->block * n] = white;
    if (end == j->blocks)
        j->state = SCAN;
    return EMPTIED;
}

/* The head with the size and the parts. */
static void begin_frame(struct picture_reader *r, struct jpeg *j, int marker,
                        const unsigned char *b, int n)
{
    int parts = n >= 6 ? b[5] : 0;
    if (j->kind || n < 6 + 3 * parts) {
        picture_give_up(r, is_damaged);
        return;
    }
    if (marker > 0xC2 || b[0] != 8 || (parts != 1 && parts != PARTS)) {
        picture_give_up(r, is_unknown);
        return;
    }
    j->kind = marker;
    j->parts = parts;
    b += 6;
    for (int i = 0; i < parts; i++, b += 3) {
        struct part *p = &j->part[i];
        p->id = b[0];
        p->h = parts > 1 ? b[1] >> 4 : 1;
        p->v = parts > 1 ? b[1] & 15 : 1;
        p->table = b[2] & 3;
        if (p->h < 1 || p->h > 4 || p->v < 1 || p->v > 4) {
            picture_give_up(r, is_damaged);
            return;
        }
        j->most_h = max(j->most_h, p->h);
        j->most_v = max(j->most_v, p->v);
    }
    if (parts == PARTS && (j->colors || (j->part[0].id == 'R' &&
                           j->part[1].id == 'G' && j->part[2].id == 'B')))
        j->main = 1;
}

static void read_tables(struct jpeg *j, const unsigned char *b, int n)
{
    while (n > 0) {
        int wide = b[0] >> 4 ? 2 : 1, size = 1 + 64 * wide;
        unsigned short *table = j->tables[b[0] & 3];
        if (n < size)
            return;
        for (int i = 0; i < 64; i++)
            table[i] = (unsigned short)(wide == 2 ? high16(b + 1 + 2 * i) :
                                        b[1 + i]);
        b += size;
        n -= size;
    }
}

static void read_codes(struct picture_reader *r, struct jpeg *j,
                       const unsigned char *b, int n)
{
    for (int tables = 0; n >= 17 && tables < 8; tables++) {
        int count = 0;
        for (int i = 1; i <= 16; i++)
            count += b[i];
        if (n < 17 + count ||
            !make_code(&j->codes[b[0] >> 4 & 1][b[0] & 3], b + 1, b + 17)) {
            picture_give_up(r, is_damaged);
            return;
        }
        b += 17 + count;
        n -= 17 + count;
    }
}

/* All scans have been read, or as many as there are. */
static void end_scans(struct picture_reader *r, struct jpeg *j, int marker)
{
    if (marker != 0xD9 && !r->problem)
        r->problem = is_cut_off;
    j->block = 0;
    if (r->some && j->kind == 0xC2)
        j->state = WAVES;
    else
        picture_give_up(r, is_damaged);
}

static int marker_step(struct picture_reader *r, struct jpeg *j)
{
    if (!find_marker(r, j)) {
        if (r->end - j->at < 2)
            end_scans(r, j, 0);
        return SEARCH / 4;
    }
    int marker = j->at[1], n;
    const unsigned char *b = j->at + 4;
    if (is_alone(marker)) {
        j->at += 2;
        return 4;
    }
    n = r->end - b >= 0 ? (int)high16(b - 2) - 2 : -1;
    if (marker == 0xD9 || n < 0 || n > r->end - b) {
        end_scans(r, j, marker);
        return 4;
    }
    j->at = b + n;
    if (is_frame(marker))
        begin_frame(r, j, marker, b, n);
    else if (marker == 0xC4)
        read_codes(r, j, b, n);
    else if (marker == 0xDA && n > 0)
        begin_scan(r, j, b, n);
    else if (marker == 0xDB)
        read_tables(j, b, n);
    else if (marker == 0xDD && n >= 2)
        j->restart = (int)high16(b);
    else if (marker == 0xEE && n >= 12 && memcmp(b, "Adobe", 5) == 0)
        j->colors = b[11] == 0;
    return 1000;
}

/* ---- rows --------------------------------------------------------------- */

/* The next block of a progressive file becomes dots. */
static int waves_step(struct jpeg *j)
{
    int waves[64], n = j->size * j->size, x = j->block % j->pitch;
    const short *from = j->waves + j->block * n;
    memset(waves, 0, sizeof(waves));
    for (int i = 0; i < 64; i++)
        if (j->place[i] >= 0)
            waves[j->place[i]] = times(from[j->place[i]], j->table[i]);
    make_dots(j, waves, j->strip + x * j->size);
    j->block++;
    if (x + 1 == j->across) {
        j->block += j->pitch - j->across;
        j->state = ROWS;
    }
    return 20 + effort(j);
}

/* Some of the rows in the strip go to the grid. */
static int rows_step(struct picture_reader *r, struct jpeg *j)
{
    struct dots *d = &r->dots;
    int n = min(DOTS, d->x.file - j->x), pitch = j->pitch * j->size;
    int rows = j->size * (j->kind == 0xC2 || j->count == 1 ? 1 :
                          j->part[j->main].v);
    dots_add(d, j->x, 1, j->strip + j->row * pitch + j->x, n);
    j->x += n;
    if (j->x < d->x.file)
        return n;
    dots_row(d, j->y++);
    j->x = 0;
    if (j->y == d->y.file) {
        r->ended = 1;
    } else if (++j->row == rows) {
        j->row = 0;
        memset(j->strip, 255, (unsigned)(rows * pitch));
        j->state = j->kind == 0xC2 ? WAVES : SCAN;
    }
    return n + d->x.grid / 2;
}

static int jpeg_step(struct picture_reader *r)
{
    struct jpeg *j = r->own;
    switch (j->state) {
    case MARKERS: return marker_step(r, j);
    case EMPTY:   return empty_step(r, j);
    case SCAN:    return scan_step(r, j);
    case WAVES:   return waves_step(j);
    default:      return rows_step(r, j);
    }
}

const struct format jpeg_format = { jpeg_size, jpeg_begin, jpeg_step };
