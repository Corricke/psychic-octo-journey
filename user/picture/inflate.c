#include "../lib.h"
#include "inflate.h"

/* ---- bits --------------------------------------------------------------- */

/* At least so many bits in hold, up to 24. After the end of the file they are
 * 0. */
static void need(struct inflate *z, int n)
{
    while (z->bits < n) {
        if (z->at == z->end && !z->more(z))
            z->missing += 8;
        else
            z->hold |= (unsigned)*z->at++ << z->bits;
        z->bits += 8;
    }
}

static unsigned take_bits(struct inflate *z, int n)
{
    unsigned v;
    need(z, n);
    v = z->hold & ((1u << n) - 1);
    z->hold >>= n;
    z->bits -= n;
    return v;
}

/* ---- codes -------------------------------------------------------------- */

#define CODES_WORK 3000         /* to make all codes for a block */

/* From the number of bits that each symbol has. 0 if there can't be such a
 * code. One that leaves some bits without a meaning is fine until they come. */
static int make_code(struct code *c, const unsigned char *bits, int n)
{
    unsigned short from[16];
    int left = 1, code = 0;
    memset(c, 0, sizeof(*c));
    for (int i = 0; i < n; i++)
        c->count[bits[i]]++;
    c->count[0] = 0;
    from[1] = 0;
    for (int i = 1; i < 16; i++) {
        left = left * 2 - c->count[i];
        if (left < 0)
            return 0;
        if (i < 15)
            from[i + 1] = (unsigned short)(from[i] + c->count[i]);
    }
    for (int i = 0; i < n; i++)
        if (bits[i])
            c->symbol[from[bits[i]]++] = (unsigned short)i;

    /* A code begins with its highest bit, but in the file the first bit is the
     * lowest one. */
    for (int length = 1, i = 0; length <= FAST_BITS; length++, code *= 2)
        for (int k = 0; k < c->count[length]; k++, i++, code++) {
            unsigned turned = 0;
            for (int bit = 0; bit < length; bit++)
                turned |= (unsigned)(code >> bit & 1) << (length - 1 - bit);
            for (; turned < 1 << FAST_BITS; turned += 1u << length)
                c->fast[turned] = (unsigned short)(c->symbol[i] * 16 + length);
        }
    return 1;
}

/* The next symbol, or -1. */
static int next_symbol(struct inflate *z, const struct code *c)
{
    int code = 0, first = 0, index = 0;
    need(z, 15);
    unsigned found = c->fast[z->hold & ((1 << FAST_BITS) - 1)];
    if (found) {
        z->hold >>= found % 16;
        z->bits -= found % 16;
        return (int)(found / 16);
    }
    for (int length = 1; length < 16; length++) {
        code |= (int)(z->hold >> (length - 1) & 1);
        if (code - first < c->count[length]) {
            z->hold >>= length;
            z->bits -= length;
            return c->symbol[index + code - first];
        }
        index += c->count[length];
        first = (first + c->count[length]) * 2;
        code *= 2;
    }
    return -1;
}

/* ---- blocks ------------------------------------------------------------- */

/* The codes for a block that brings its own. 0 if something is wrong. */
static int read_codes(struct inflate *z)
{
    static const unsigned char order[19] = {
        16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
    };
    unsigned char bits[288 + 32 + 138] = { 0 };
    int literals = (int)take_bits(z, 5) + 257;
    int distances = (int)take_bits(z, 5) + 1;
    int lengths = (int)take_bits(z, 4) + 4;
    z->work = CODES_WORK;
    z->usual = 0;
    if (literals > 286)
        return 0;
    for (int i = 0; i < lengths; i++)
        bits[order[i]] = (unsigned char)take_bits(z, 3);
    if (!make_code(&z->literals, bits, 19))
        return 0;
    memset(bits, 0, 19);
    for (int i = 0; i < literals + distances; ) {
        int symbol = next_symbol(z, &z->literals), again = 1;
        if (symbol < 0 || (symbol == 16 && !i))
            return 0;
        if (symbol == 16) {
            symbol = bits[i - 1];
            again = 3 + (int)take_bits(z, 2);
        } else if (symbol > 16) {
            again = symbol == 17 ? 3 + (int)take_bits(z, 3) :
                                   11 + (int)take_bits(z, 7);
            symbol = 0;
        }
        while (again--)
            bits[i++] = (unsigned char)symbol;
    }
    return make_code(&z->literals, bits, literals) &&
           make_code(&z->distances, bits + literals, distances);
}

static void usual_codes(struct inflate *z)
{
    unsigned char bits[288];
    if (z->usual)
        return;
    z->work = CODES_WORK;
    z->usual = 1;
    memset(bits, 8, 144);
    memset(bits + 144, 9, 256 - 144);
    memset(bits + 256, 7, 280 - 256);
    memset(bits + 280, 8, 288 - 280);
    make_code(&z->literals, bits, 288);
    memset(bits, 5, 30);
    make_code(&z->distances, bits, 30);
}

static void begin_block(struct inflate *z)
{
    if (z->last) {
        z->state = Z_ENDED;
        return;
    }
    z->work = 20;
    z->last = (int)take_bits(z, 1);
    unsigned kind = take_bits(z, 2);
    z->state = kind == 0 ? Z_STORED : kind == 3 ? Z_WRONG : Z_CODES;
    if (kind == 0) {
        take_bits(z, z->bits % 8);
        unsigned n = take_bits(z, 16);
        if ((take_bits(z, 16) ^ n) != 0xFFFF)
            z->state = Z_WRONG;
        z->stored = (int)n;
    } else if (kind == 1) {
        usual_codes(z);
    } else if (kind == 2 && !read_codes(z)) {
        z->state = Z_WRONG;
    }
}

/* How long a copy is and how far back it begins, by the symbols for that.
 * There are so many bytes until now. */
static void begin_copy(struct inflate *z, int symbol, unsigned out)
{
    int extra = symbol < 265 || symbol == 285 ? 0 : (symbol - 261) / 4;
    z->length = symbol == 285 ? 258 : symbol < 265 ? symbol - 254 :
                ((4 + (symbol - 1) % 4) << extra) + 3 +
                (int)take_bits(z, extra);
    symbol = next_symbol(z, &z->distances);
    if (symbol < 0 || symbol > 29) {
        z->state = Z_WRONG;
        return;
    }
    extra = symbol < 4 ? 0 : symbol / 2 - 1;
    z->distance = symbol < 4 ? (unsigned)symbol + 1 :
                  ((2u + (unsigned)symbol % 2) << extra) + 1 +
                  take_bits(z, extra);
    if (z->distance > out)
        z->state = Z_WRONG;
}

const unsigned char *inflate(struct inflate *z, int most, int *n)
{
    unsigned char *begin = z->window + z->out % WINDOW, *to = begin;
    int room = (int)(WINDOW - z->out % WINDOW);
    unsigned char *end = to + (most < room ? most : room);
    z->work = 0;
    if (z->state == Z_BEGIN) {
        unsigned head = take_bits(z, 8) << 8;
        head |= take_bits(z, 8);
        z->state = head % 31 || (head >> 8 & 15) != 8 || head & 32 ? Z_WRONG :
                   Z_BLOCK;
    } else if (z->state == Z_BLOCK) {
        begin_block(z);
    }
    while (to < end) {
        if (z->length && z->state == Z_CODES) {
            unsigned from = (unsigned)(to - z->window) - z->distance;
            for (; z->length && to < end; z->length--)
                *to++ = z->window[from++ % WINDOW];
        } else if (z->missing > z->bits) {
            z->state = Z_CUT_OFF;       /* some of these bits aren't there */
            break;
        } else if (z->state == Z_STORED && z->stored) {
            *to++ = (unsigned char)take_bits(z, 8);
            z->stored--;
        } else if (z->state == Z_CODES) {
            int symbol = next_symbol(z, &z->literals);
            if (symbol >= 0 && symbol < 256)
                *to++ = (unsigned char)symbol;
            else if (symbol == 256)
                z->state = Z_BLOCK;
            else if (symbol > 256 && symbol < 286)
                begin_copy(z, symbol, z->out + (unsigned)(to - begin));
            else
                z->state = Z_WRONG;
        } else {
            if (z->state == Z_STORED)
                z->state = Z_BLOCK;
            break;
        }
    }
    *n = (int)(to - begin);
    z->out += (unsigned)*n;
    if (z->out >= 2 * WINDOW)           /* only its place in the window counts,
                                         * and that all of that is there */
        z->out -= WINDOW;
    return begin;
}
