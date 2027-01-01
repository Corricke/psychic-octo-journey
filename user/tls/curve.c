#include "curve.h"
#include "../lib.h"

/* How much a step does, counted in words that are multiplied: a product of two
 * numbers of n words needs n * n. */
#define STEP 16384

enum { REFUSED, DONE, INVERT, MULTIPLY, PREPARE, SQUARE, ENTER, POWER };

static void copy(uint32_t *r, const uint32_t *a, int n)
{
    memcpy(r, a, (size_t)n * sizeof(*r));
}

/* ---- the curves y^2 = x^3 - 3x + b -------------------------------------- */

/* From SP 800-186: the prime number p, the order n, and b, x and y in the form
 * for mod_mul, that is times R modulo p. So is 1; and there is R * R. */

static const uint32_t p_256[] = {
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000,
    0x00000000, 0x00000000, 0x00000001, 0xFFFFFFFF
};
static const uint32_t p_square_256[] = {
    0x00000003, 0x00000000, 0xFFFFFFFF, 0xFFFFFFFB,
    0xFFFFFFFE, 0xFFFFFFFF, 0xFFFFFFFD, 0x00000004
};
static const uint32_t n_256[] = {
    0xFC632551, 0xF3B9CAC2, 0xA7179E84, 0xBCE6FAAD,
    0xFFFFFFFF, 0xFFFFFFFF, 0x00000000, 0xFFFFFFFF
};
static const uint32_t n_square_256[] = {
    0xBE79EEA2, 0x83244C95, 0x49BD6FA6, 0x4699799C,
    0x2B6BEC59, 0x2845B239, 0xF3D95620, 0x66E12D94
};
static const uint32_t one_256[] = {
    0x00000001, 0x00000000, 0x00000000, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFE, 0x00000000
};
static const uint32_t b_256[] = {
    0x29C4BDDF, 0xD89CDF62, 0x78843090, 0xACF005CD,
    0xF7212ED6, 0xE5A220AB, 0x04874834, 0xDC30061D
};
static const uint32_t x_256[] = {
    0x18A9143C, 0x79E730D4, 0x5FEDB601, 0x75BA95FC,
    0x77622510, 0x79FB732B, 0xA53755C6, 0x18905F76
};
static const uint32_t y_256[] = {
    0xCE95560A, 0xDDF25357, 0xBA19E45C, 0x8B4AB8E4,
    0xDD21F325, 0xD2E88688, 0x25885D85, 0x8571FF18
};

static const uint32_t p_384[] = {
    0xFFFFFFFF, 0x00000000, 0x00000000, 0xFFFFFFFF,
    0xFFFFFFFE, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF
};
static const uint32_t p_square_384[] = {
    0x00000001, 0xFFFFFFFE, 0x00000000, 0x00000002,
    0x00000000, 0xFFFFFFFE, 0x00000000, 0x00000002,
    0x00000001, 0x00000000, 0x00000000, 0x00000000
};
static const uint32_t n_384[] = {
    0xCCC52973, 0xECEC196A, 0x48B0A77A, 0x581A0DB2,
    0xF4372DDF, 0xC7634D81, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF
};
static const uint32_t n_square_384[] = {
    0x19B409A9, 0x2D319B24, 0xDF1AA419, 0xFF3D81E5,
    0xFCB82947, 0xBC3E483A, 0x4AAB1CC5, 0xD40D4917,
    0x28266895, 0x3FB05B7A, 0x2B39BF21, 0x0C84EE01
};
static const uint32_t one_384[] = {
    0x00000001, 0xFFFFFFFF, 0xFFFFFFFF, 0x00000000,
    0x00000001, 0x00000000, 0x00000000, 0x00000000,
    0x00000000, 0x00000000, 0x00000000, 0x00000000
};
static const uint32_t b_384[] = {
    0x9D412DCC, 0x08118871, 0x7A4C32EC, 0xF729ADD8,
    0x1920022E, 0x77F2209B, 0x94938AE2, 0xE3374BEE,
    0x1F022094, 0xB62B21F4, 0x604FBFF9, 0xCD08114B
};
static const uint32_t x_384[] = {
    0x49C0B528, 0x3DD07566, 0xA0D6CE38, 0x20E378E2,
    0x541B4D6E, 0x879C3AFC, 0x59A30EFF, 0x64548684,
    0x614EDE2B, 0x812FF723, 0x299E1513, 0x4D3AADC2
};
static const uint32_t y_384[] = {
    0x4B03A4FE, 0x23043DAD, 0x7BB4A9AC, 0xA1BFA8BF,
    0x2E83B050, 0x8BADE756, 0x68F4FFD9, 0xC6C35219,
    0x3969A840, 0xDD800226, 0x5A15C5E9, 0x2B78ABC2
};

static const struct curve {
    int size;                   /* words */
    struct modulus p, n;        /* x and y are modulo p; n is the order */
    const uint32_t *one, *b, *x, *y;    /* 1, and the point to begin with */
} p256 = {
    8, { 8, 0x00000001, p_256, p_square_256 },
    { 8, 0xEE00BC4F, n_256, n_square_256 }, one_256, b_256, x_256, y_256
}, p384 = {
    12, { 12, 0x00000001, p_384, p_square_384 },
    { 12, 0xE88FDC45, n_384, n_square_384 }, one_384, b_384, x_384, y_384
};

static const struct curve *curve_of(int group)
{
    return group == GROUP_P256 ? &p256 : &p384;
}

/* r = a1 * b2 + a2 * b1, when a1 * b1 and a2 * b2 are known. */
static void cross(uint32_t *r, const uint32_t *a1, const uint32_t *a2,
                  const uint32_t *b1, const uint32_t *b2, const uint32_t *one,
                  const uint32_t *two, const struct modulus *p)
{
    uint32_t a[WORDS_CURVE], b[WORDS_CURVE];
    mod_add(a, a1, a2, p);
    mod_add(b, b1, b2, p);
    mod_mul(r, a, b, p);
    mod_sub(r, r, one, p);
    mod_sub(r, r, two, p);
}

static void three_times(uint32_t *r, const uint32_t *a,
                        const struct modulus *p)
{
    uint32_t twice[WORDS_CURVE];
    mod_add(twice, a, a, p);
    mod_add(r, twice, a, p);
}

/* r = a + b, where r may be one of them. This is right for all points: also for
 * twice the same, a point and its opposite, and the one at infinity, which is
 * (0 : 1 : 0). These are the complete formulas of Renes, Costello and Batina
 * (eprint 2015/1060), for a = -3:
 *
 *   u = 3 (b z1z2 - x1z2 - x2z1)
 *   v = 3 (x1x2 - z1z2)
 *   w = 3 (b (x1z2 + x2z1) - x1x2 - 3 z1z2)
 *   x = (x1y2 + x2y1) (y1y2 - u) - (y1z2 + y2z1) w
 *   y = (y1y2 + u) (y1y2 - u) + v w
 *   z = (y1z2 + y2z1) (y1y2 + u) + (x1y2 + x2y1) v
 */
static void add(struct point *r, const struct point *a, const struct point *b,
                const struct curve *c)
{
    const struct modulus *p = &c->p;
    uint32_t xx[WORDS_CURVE], yy[WORDS_CURVE], zz[WORDS_CURVE];
    uint32_t xy[WORDS_CURVE], xz[WORDS_CURVE], yz[WORDS_CURVE];
    uint32_t u[WORDS_CURVE], v[WORDS_CURVE], w[WORDS_CURVE], t[WORDS_CURVE];

    mod_mul(xx, a->x, b->x, p);
    mod_mul(yy, a->y, b->y, p);
    mod_mul(zz, a->z, b->z, p);
    cross(xy, a->x, a->y, b->x, b->y, xx, yy, p);
    cross(xz, a->x, a->z, b->x, b->z, xx, zz, p);
    cross(yz, a->y, a->z, b->y, b->z, yy, zz, p);

    mod_mul(u, c->b, zz, p);
    mod_sub(u, u, xz, p);
    three_times(u, u, p);

    mod_mul(w, c->b, xz, p);
    mod_sub(w, w, xx, p);
    three_times(t, zz, p);
    mod_sub(w, w, t, p);
    three_times(w, w, p);

    mod_sub(v, xx, zz, p);
    three_times(v, v, p);

    mod_sub(t, yy, u, p);       /* y1y2 - u, */
    mod_add(u, yy, u, p);       /* and y1y2 + u */
    mod_mul(xx, xy, t, p);
    mod_mul(yy, yz, w, p);
    mod_sub(r->x, xx, yy, p);
    mod_mul(xx, u, t, p);
    mod_mul(yy, v, w, p);
    mod_add(r->y, xx, yy, p);
    mod_mul(xx, yz, u, p);
    mod_mul(yy, xy, v, p);
    mod_add(r->z, xx, yy, p);
}

/* The point with these x and y, if there is one: both have to be less than p,
 * and to fit the equation. All others of the curve are of the same order. */
static int point_from(struct point *r, const unsigned char *bytes, size_t n,
                      const struct curve *c)
{
    const struct modulus *p = &c->p;
    size_t size = (size_t)c->size * 4;
    uint32_t left[WORDS_CURVE], right[WORDS_CURVE], t[WORDS_CURVE];

    if (n != 1 + 2 * size || bytes[0] != 4)
        return 0;
    number_from(left, c->size, bytes + 1, size);
    number_from(right, c->size, bytes + 1 + size, size);
    if (!number_less(left, p->m, c->size) || !number_less(right, p->m, c->size))
        return 0;
    mod_mul(r->x, left, p->square, p);
    mod_mul(r->y, right, p->square, p);
    copy(r->z, c->one, c->size);

    mod_mul(left, r->y, r->y, p);
    mod_mul(t, r->x, r->x, p);
    mod_sub(t, t, c->one, p);
    mod_sub(t, t, c->one, p);
    mod_sub(t, t, c->one, p);
    mod_mul(right, t, r->x, p);
    mod_add(right, right, c->b, p);
    return memcmp(left, right, size) == 0;
}

static void begin_point(struct point *r, const struct curve *c)
{
    copy(r->x, c->x, c->size);
    copy(r->y, c->y, c->size);
    copy(r->z, c->one, c->size);
}

static void no_point(struct point *r, const struct curve *c)
{
    memset(r, 0, sizeof(*r));
    copy(r->y, c->one, c->size);
}

/* sum = times[0] * table[1] + times[1] * table[2], which are there already. */
static void multiply_begin(struct multiply *w, const struct curve *c)
{
    no_point(&w->table[0], c);
    add(&w->table[3], &w->table[1], &w->table[2], c);
    no_point(&w->sum, c);
    w->left = c->size * 32;
}

/* Does so many bits as a step may take, and tells if there are more. All bits
 * are the same work, and which of the four points is added can't be seen: all
 * of them are read. */
static int multiply_step(struct multiply *w, const struct curve *c)
{
    for (int i = STEP / (28 * c->size * c->size); w->left && i > 0; i--) {
        struct point one;
        w->left--;
        uint32_t which = number_bit(w->times[0], w->left) |
                         number_bit(w->times[1], w->left) << 1;
        for (uint32_t j = 0; j < 4; j++) {
            uint32_t mask = mask_if(is_zero(j ^ which));
            number_take(one.x, w->table[j].x, mask, c->size);
            number_take(one.y, w->table[j].y, mask, c->size);
            number_take(one.z, w->table[j].z, mask, c->size);
        }
        add(&w->sum, &w->sum, &w->sum, c);
        add(&w->sum, &w->sum, &one, c);
    }
    return w->left != 0;
}

/* ---- 1 / x -------------------------------------------------------------- */

static void invert_begin(struct invert *v, const uint32_t *x, int bits, int n)
{
    copy(v->x, x, n);
    copy(v->r, x, n);
    v->left = bits - 1;
}

static int invert_step(struct invert *v, const struct modulus *m)
{
    uint32_t t[WORDS_CURVE];
    for (int i = STEP / (2 * m->size * m->size); v->left && i > 0; i--)
        mod_invert(v->r, v->x, t, --v->left, m);
    return v->left != 0;
}

/* ---- X25519 ------------------------------------------------------------- */

static const uint32_t p_25519[] = {
    0xFFFFFFED, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF,
    0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0x7FFFFFFF
};
/* R is 38 modulo p, so these are 38 * 38, 38, and 121665 * 38. */
static const uint32_t square_25519[8] = { 1444 };
static const uint32_t one_25519[8] = { 38 };
static const uint32_t a24[8] = { 4623270 };
static const struct modulus m25519 = {
    8, 0x286BCA1B, p_25519, square_25519
};

static void ladder_begin(struct ladder *l, const unsigned char *key,
                         const unsigned char *u)
{
    unsigned char bytes[32];

    memset(l, 0, sizeof(*l));
    /* Here the lowest byte comes first, and some of the bits don't count. */
    for (int i = 0; i < 32; i++)
        bytes[i] = key[31 - i];
    bytes[31] &= 0xF8;
    bytes[0] = (unsigned char)((bytes[0] & 0x7F) | 0x40);
    number_from(l->k, 8, bytes, 32);
    for (int i = 0; i < 32; i++)
        bytes[i] = u[31 - i];
    bytes[0] &= 0x7F;
    number_from(l->x2, 8, bytes, 32);
    wipe(bytes, sizeof(bytes));

    mod_mul(l->x1, l->x2, square_25519, &m25519);
    copy(l->x2, one_25519, 8);
    copy(l->x3, l->x1, 8);
    copy(l->z3, one_25519, 8);
    l->left = 255;
}

static int ladder_step(struct ladder *l)
{
    const struct modulus *m = &m25519;
    uint32_t a[8], aa[8], b[8], bb[8], e[8], da[8], cb[8];

    for (int i = STEP / (10 * 8 * 8); l->left && i > 0; i--) {
        uint32_t bit = number_bit(l->k, --l->left);
        uint32_t mask = mask_if(l->swap ^ bit);
        l->swap = bit;
        number_swap(l->x2, l->x3, mask, 8);
        number_swap(l->z2, l->z3, mask, 8);

        mod_add(a, l->x2, l->z2, m);
        mod_sub(b, l->x2, l->z2, m);
        mod_add(e, l->x3, l->z3, m);
        mod_mul(cb, e, b, m);
        mod_sub(e, l->x3, l->z3, m);
        mod_mul(da, e, a, m);
        mod_mul(aa, a, a, m);
        mod_mul(bb, b, b, m);
        mod_sub(e, aa, bb, m);

        mod_add(a, da, cb, m);
        mod_mul(l->x3, a, a, m);
        mod_sub(a, da, cb, m);
        mod_mul(b, a, a, m);
        mod_mul(l->z3, b, l->x1, m);
        mod_mul(l->x2, aa, bb, m);
        mod_mul(a, e, a24, m);
        mod_add(a, a, aa, m);
        mod_mul(l->z2, a, e, m);
    }
    /* The lowest bit of a key is 0, so nothing is left to be swapped back. */
    return l->left != 0;
}

/* ---- a key for two ------------------------------------------------------ */

/* From the form for multiplying into bytes, the highest first. */
static void bytes_of(unsigned char *bytes, const uint32_t *x,
                     const struct modulus *m)
{
    static const uint32_t one[WORDS_CURVE] = { 1 };
    uint32_t t[WORDS_CURVE];
    mod_mul(t, x, one, m);
    number_to(bytes, t, m->size);
}

void exchange_begin_with(struct exchange *e, int group,
                         const unsigned char *key)
{
    static const unsigned char nine[32] = { 9 };

    memset(e, 0, sizeof(*e));
    e->group = group;
    e->state = MULTIPLY;
    if (group == GROUP_X25519) {
        e->ours_size = e->secret_size = 32;
        memcpy(e->key, key, 32);
        ladder_begin(&e->work.ladder, key, nine);
        return;
    }
    const struct curve *c = curve_of(group);
    struct multiply *w = &e->work.multiply;
    e->secret_size = c->size * 4;
    e->ours_size = 1 + 2 * e->secret_size;
    memcpy(e->key, key, (size_t)e->secret_size);
    number_from(w->times[0], c->size, key, (size_t)e->secret_size);
    begin_point(&w->table[1], c);
    no_point(&w->table[2], c);
    multiply_begin(w, c);
}

void exchange_begin(struct exchange *e, int group)
{
    unsigned char key[SECRET_MAX];
    uint32_t k[WORDS_CURVE], good;

    /* From 1 to n - 1, each as likely as another. Few are thrown away, and they
     * say nothing about the one that is taken. */
    do {
        random_bytes(key, sizeof(key));
        good = 1;
        if (group != GROUP_X25519) {
            const struct curve *c = curve_of(group);
            number_from(k, c->size, key, (size_t)c->size * 4);
            good = number_less(k, c->n.m, c->size) &
                   (number_is_zero(k, c->size) ^ 1);
        }
    } while (!good);
    exchange_begin_with(e, group, key);
    wipe(key, sizeof(key));
    wipe(k, sizeof(k));
}

int exchange_with(struct exchange *e, const unsigned char *theirs, size_t n)
{
    e->with_theirs = 1;
    e->state = REFUSED;
    if (e->group == GROUP_X25519) {
        if (n != 32)
            return 0;
        ladder_begin(&e->work.ladder, e->key, theirs);
    } else {
        const struct curve *c = curve_of(e->group);
        struct multiply *w = &e->work.multiply;
        if (!point_from(&w->table[1], theirs, n, c))
            return 0;
        number_from(w->times[0], c->size, e->key, (size_t)c->size * 4);
        no_point(&w->table[2], c);
        multiply_begin(w, c);
    }
    e->state = MULTIPLY;
    return 1;
}

static int finish_ladder(struct exchange *e)
{
    unsigned char bytes[32], *out = e->with_theirs ? e->secret : e->ours;
    unsigned any = 0;
    uint32_t x[8];

    mod_mul(x, e->work.ladder.x2, e->invert.r, &m25519);
    bytes_of(bytes, x, &m25519);
    for (int i = 0; i < 32; i++)
        any |= out[i] = bytes[31 - i];
    return any != 0;
}

static int finish_point(struct exchange *e, const struct curve *c)
{
    const struct point *p = &e->work.multiply.sum;
    uint32_t x[WORDS_CURVE], y[WORDS_CURVE];

    if (number_is_zero(p->z, c->size))
        return 0;
    mod_mul(x, p->x, e->invert.r, &c->p);
    if (e->with_theirs) {
        bytes_of(e->secret, x, &c->p);
        return 1;
    }
    mod_mul(y, p->y, e->invert.r, &c->p);
    e->ours[0] = 4;
    bytes_of(e->ours + 1, x, &c->p);
    bytes_of(e->ours + 1 + c->size * 4, y, &c->p);
    return 1;
}

static __attribute__((noinline)) int step_exchange(struct exchange *e)
{
    int ladder = e->group == GROUP_X25519;
    const struct curve *c = curve_of(e->group);

    if (e->state == MULTIPLY) {
        if (ladder ? ladder_step(&e->work.ladder)
                   : multiply_step(&e->work.multiply, c))
            return CRYPTO_BUSY;
        if (ladder)
            invert_begin(&e->invert, e->work.ladder.z2, 255, 8);
        else
            invert_begin(&e->invert, e->work.multiply.sum.z, c->size * 32,
                         c->size);
        e->state = INVERT;
        return CRYPTO_BUSY;
    }
    if (e->state == INVERT) {
        if (invert_step(&e->invert, ladder ? &m25519 : &c->p))
            return CRYPTO_BUSY;
        e->state = (ladder ? finish_ladder(e) : finish_point(e, c)) ? DONE
                                                                    : REFUSED;
    }
    return e->state == DONE;
}

/* What a step has left on the stack says something about the key. This one has
 * the same place there, and more of it than all the functions above need. (That
 * is so because the compiler may not put either of the two into exchange_step.)
 */
static __attribute__((noinline)) void wipe_stack(void)
{
    unsigned char used[2048];
    wipe(used, sizeof(used));
}

int exchange_step(struct exchange *e)
{
    int r = step_exchange(e);
    wipe_stack();
    return r;
}

/* ---- ECDSA -------------------------------------------------------------- */

/* One of the two numbers of a signature, from strict DER: as short as possible,
 * and not negative. It has to be from 1 to n - 1. Returns what follows it, or
 * null. */
static const unsigned char *number_in(const unsigned char *p,
                                      const unsigned char *end,
                                      uint32_t *r, const struct curve *c)
{
    if (end - p < 2 || p[0] != 0x02 || p[1] < 1 || p[1] > end - p - 2)
        return 0;
    size_t n = p[1];
    p += 2;
    if (p[0] & 0x80 || (n > 1 && p[0] == 0 && !(p[1] & 0x80)))
        return 0;
    const unsigned char *next = p + n;
    if (n > 1 && p[0] == 0)
        p++, n--;
    if (n > (size_t)c->size * 4)
        return 0;
    number_from(r, c->size, p, n);
    if (number_is_zero(r, c->size) || !number_less(r, c->n.m, c->size))
        return 0;
    return next;
}

void check_ecdsa(struct check *k, int group,
                 const unsigned char *public, size_t public_size,
                 const unsigned char *digest, size_t digest_size,
                 const unsigned char *signature, size_t size)
{
    const struct curve *c = curve_of(group);
    struct multiply *w = &k->work.ecdsa.multiply;
    const unsigned char *p = signature, *end = p + size;
    uint32_t s[WORDS_CURVE], t[WORDS_CURVE];

    memset(k, 0, sizeof(*k));   /* and so it is REFUSED */
    k->group = group;
    if (group != GROUP_P256 && group != GROUP_P384)
        return;
    /* Both numbers are short enough for a length of one byte. */
    if (size < 2 || p[0] != 0x30 || p[1] >= 0x80 || p[1] != size - 2)
        return;
    p = number_in(p + 2, end, k->work.ecdsa.r, c);
    if (p)
        p = number_in(p, end, s, c);
    if (!p || p != end)
        return;
    if (!point_from(&w->table[2], public, public_size, c))
        return;

    /* As many bits of the digest as the order has, or all of them. The number
     * can still be larger than the order: mod_mul doesn't mind. */
    if (digest_size > (size_t)c->size * 4)
        digest_size = (size_t)c->size * 4;
    number_from(w->times[0], c->size, digest, digest_size);

    mod_mul(t, s, c->n.square, &c->n);
    invert_begin(&k->work.ecdsa.invert, t, c->size * 32, c->size);
    k->state = INVERT;
}

static int step_ecdsa(struct check *k)
{
    const struct curve *c = curve_of(k->group);
    struct multiply *w = &k->work.ecdsa.multiply;
    struct invert *v = &k->work.ecdsa.invert;
    uint32_t *r = k->work.ecdsa.r, t[WORDS_CURVE], x[WORDS_CURVE];

    if (k->state == INVERT) {
        if (invert_step(v, &c->n))
            return CRYPTO_BUSY;
        mod_mul(t, w->times[0], v->r, &c->n);
        copy(w->times[0], t, c->size);
        mod_mul(w->times[1], r, v->r, &c->n);
        begin_point(&w->table[1], c);
        multiply_begin(w, c);
        k->state = MULTIPLY;
        return CRYPTO_BUSY;
    }
    if (multiply_step(w, c))
        return CRYPTO_BUSY;

    /* Is x / z equal to r modulo n? That is x = r * z, without a division. As x
     * is modulo p, which is larger, it can also be r + n. */
    k->state = REFUSED;
    if (number_is_zero(w->sum.z, c->size))
        return 0;
    do {
        mod_mul(t, r, c->p.square, &c->p);
        mod_mul(x, t, w->sum.z, &c->p);
        if (memcmp(x, w->sum.x, (size_t)c->size * 4) == 0)
            k->state = DONE;
    } while (k->state != DONE && !number_add(r, r, c->n.m, c->size) &&
             number_less(r, c->p.m, c->size));
    return k->state == DONE;
}

/* ---- RSA ---------------------------------------------------------------- */

void check_rsa(struct check *k, const unsigned char *modulus,
               size_t modulus_size, uint32_t exponent, int digest_kind,
               const unsigned char *digest, int padding,
               const unsigned char *signature, size_t size)
{
    struct power *w = &k->work.rsa;
    struct modulus *m = &w->modulus;

    memset(k, 0, sizeof(*k));   /* and so it is REFUSED */
    while (modulus_size && !modulus[0])
        modulus++, modulus_size--;
    if (modulus_size < RSA_MIN || modulus_size > RSA_MAX ||
        size != modulus_size || !(modulus[modulus_size - 1] & 1))
        return;
    w->bits = (int)modulus_size * 8;
    for (int top = modulus[0]; !(top & 0x80); top <<= 1)
        w->bits--;
    if (w->bits < RSA_MIN * 8 || exponent < 3 || !(exponent & 1))
        return;
    m->size = (int)(modulus_size + 3) / 4;
    m->m = w->m;
    m->square = w->square;
    number_from(w->m, m->size, modulus, modulus_size);
    m->inverse = word_inverse(w->m[0]);
    number_from(w->x, m->size, signature, size);
    if (!number_less(w->x, w->m, m->size))
        return;
    w->exponent = exponent;
    for (w->left = 31; !(exponent >> w->left); w->left--)
        ;
    k->digest_kind = digest_kind;
    k->padding = padding;
    memcpy(k->digest, digest, (size_t)digest_kind);
    k->state = PREPARE;
}

/* The way to R * R modulo m, where n is the size. Doubling leads from the
 * highest bit of m to R, and on to 2^n * R. The product of 2^i * R with itself
 * is 2^2i * R, as mod_mul takes one R away: 5 of those lead to 2^32n * R. */
static void prepare(struct power *w)
{
    const struct modulus *m = &w->modulus;
    int n = m->size;

    memset(w->r, 0, sizeof(w->r));
    w->r[(w->bits - 1) / 32] = 1u << (w->bits - 1) % 32;
    for (int i = w->bits - 1; i < 32 * n + n; i++)
        mod_add(w->r, w->r, w->r, m);
    w->squares = 5;
}

/* What follows the padding of PKCS #1 and stands before the digest: which hash
 * it is, in DER. */
static int right_pkcs1(const struct check *k, const unsigned char *p,
                       size_t size)
{
    unsigned char kind[] = {
        0x30, 0x31, 0x30, 0x0D, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01,
        0x65, 0x03, 0x04, 0x02, 0x01, 0x05, 0x00, 0x04, 0x20
    };
    size_t n = (size_t)k->digest_kind;
    size_t filling = size - 3 - sizeof(kind) - n;

    kind[1] = (unsigned char)(17 + n);
    kind[14] = k->digest_kind == HASH_256 ? 1 : k->digest_kind == HASH_384 ? 2
                                                                           : 3;
    kind[18] = (unsigned char)n;

    if (p[0] != 0 || p[1] != 1)
        return 0;
    p += 2;
    for (; filling; filling--)
        if (*p++ != 0xFF)
            return 0;
    return *p == 0 && same_bytes(p + 1, kind, sizeof(kind)) &&
           same_bytes(p + 1 + sizeof(kind), k->digest, n);
}

/* RFC 8017 9.1.2. The number has one bit less than the modulus: if that begins
 * with a byte of its own, this byte is 0. */
static int right_pss(const struct check *k, unsigned char *p, size_t size,
                     int bits)
{
    static const unsigned char zeros[8];
    size_t n = (size_t)k->digest_kind;
    unsigned char mask[HASH_MAX], count[4] = { 0 };
    unsigned char top = (unsigned char)(0xFF >> (8 * size - (size_t)bits + 1));
    struct hash h;

    if (p[0] & (unsigned char)~top)
        return 0;
    if (!top) {
        p++, size--;
        top = 0xFF;
    }
    size_t rest = size - n - 1;         /* before the hash */
    const unsigned char *theirs = p + rest;
    if (p[size - 1] != 0xBC)
        return 0;

    for (size_t i = 0; i < rest; i++) {
        if (i % n == 0) {
            count[3] = (unsigned char)(i / n);
            hash_begin(&h, k->digest_kind);
            hash_add(&h, theirs, n);
            hash_add(&h, count, 4);
            hash_end(&h, mask);
        }
        p[i] ^= mask[i % n];
    }
    p[0] &= top;
    for (size_t i = 0; i < rest - n - 1; i++)
        if (p[i])
            return 0;
    if (p[rest - n - 1] != 1)
        return 0;

    hash_begin(&h, k->digest_kind);
    hash_add(&h, zeros, 8);
    hash_add(&h, k->digest, n);
    hash_add(&h, p + rest - n, n);      /* the salt */
    hash_end(&h, mask);
    return same_bytes(mask, theirs, n);
}

static int step_rsa(struct check *k)
{
    static const uint32_t one[WORDS_RSA] = { 1 };
    struct power *w = &k->work.rsa;
    const struct modulus *m = &w->modulus;
    int n = m->size;

    if (k->state == PREPARE) {
        prepare(w);
        k->state = SQUARE;
        return CRYPTO_BUSY;
    }
    for (int i = STEP / (n * n); i > 0; i--) {
        if (k->state == SQUARE) {
            mod_mul(w->t, w->r, w->r, m);
            copy(w->r, w->t, n);
            if (--w->squares)
                continue;
            copy(w->square, w->r, n);
            k->state = ENTER;
        } else if (k->state == ENTER) {
            mod_mul(w->r, w->x, w->square, m);
            copy(w->x, w->r, n);
            k->state = POWER;
        } else if (w->left) {
            w->left--;
            mod_power(w->r, w->x, w->t, w->exponent >> w->left & 1, m);
        } else {
            unsigned char *bytes = (unsigned char *)w->x;
            size_t size = (size_t)(w->bits + 7) / 8;
            mod_mul(w->t, w->r, one, m);
            number_to(bytes, w->t, n);
            bytes += (size_t)n * 4 - size;
            if (k->padding == PADDING_PSS ? right_pss(k, bytes, size, w->bits)
                                          : right_pkcs1(k, bytes, size))
                k->state = DONE;
            else
                k->state = REFUSED;
            return k->state == DONE;
        }
    }
    return CRYPTO_BUSY;
}

int check_step(struct check *k)
{
    if (k->state == REFUSED || k->state == DONE)
        return k->state == DONE;
    return k->state == INVERT || k->state == MULTIPLY ? step_ecdsa(k)
                                                      : step_rsa(k);
}
