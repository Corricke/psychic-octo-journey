#include "../lib.h"
#include "../inet.h"
#include "certificate.h"
#include "roots.h"

/* ---- DER ----------------------------------------------------------------- */

/* Every element is a byte that says what it is, its size, and what is in it.
 * There is only one way to write each. */
#define BOOLEAN     0x01
#define INTEGER     0x02
#define BIT_STRING  0x03
#define BYTE_STRING 0x04
#define OBJECT      0x06
#define UTC_TIME    0x17
#define TIME        0x18
#define SEQUENCE    0x30
#define OWN(n)      (0x80 | (n))        /* what the number means says the */
#define OWN_WITH(n) (0xA0 | (n))        /* element around it */

int bytes_equal(const struct bytes *a, const struct bytes *b)
{
    return a->size == b->size && memcmp(a->at, b->at, a->size) == 0;
}

/* Is it exactly this? */
#define IS(b, ...) (sizeof((const unsigned char[]){ __VA_ARGS__ }) == \
        (b).size && memcmp((b).at, (const unsigned char[]){ __VA_ARGS__ }, \
                           (b).size) == 0)

/* Take the next element: returns what it is, and in *in what is in it. 0 if
 * there is none, or it is wrong. */
static int take(struct bytes *from, struct bytes *in)
{
    const unsigned char *p = from->at;
    size_t left = from->size, n;
    if (left < 2 || (*p & 31) == 31)
        return 0;
    n = p[1];
    left -= 2;
    if (n >= 128) {
        size_t digits = n & 127;
        if (!digits || digits > 3 || digits > left)
            return 0;
        n = 0;
        for (size_t i = 0; i < digits; i++)
            n = n << 8 | p[2 + i];
        if (n < 128 || !(n >> 8 * (digits - 1)))
            return 0;           /* a shorter one would have done */
        p += digits;
        left -= digits;
    }
    if (n > left)
        return 0;
    in->at = p + 2;
    in->size = n;
    int kind = *from->at;
    from->at = in->at + n;
    from->size = left - n;
    return kind;
}

/* The same if it is of this kind; otherwise it stays, and 0. */
static int take_a(int kind, struct bytes *from, struct bytes *in)
{
    return from->size && *from->at == kind && take(from, in);
}

/* The same with the bytes that say what it is. */
static int take_whole(int kind, struct bytes *from, struct bytes *all)
{
    struct bytes in;
    all->at = from->at;
    if (!take_a(kind, from, &in))
        return 0;
    all->size = (size_t)(from->at - all->at);
    return 1;
}

static int is_number(const struct bytes *b)
{
    return b->size && (b->size == 1 || (b->at[0] != 0 && b->at[0] != 0xFF) ||
                       (b->at[0] ^ b->at[1]) & 0x80);
}

/* A number that isn't less than 0 and fits. */
static int take_small(struct bytes *from, unsigned *value)
{
    struct bytes in;
    if (!take_a(INTEGER, from, &in) || !is_number(&in) || in.at[0] & 0x80 ||
        in.size > 5 || (in.size == 5 && in.at[0]))
        return 0;
    *value = 0;
    for (size_t i = 0; i < in.size; i++)
        *value = *value << 8 | in.at[i];
    return 1;
}

/* Yes or no, if it is there. No should be left out, but some do say it. */
static int take_flag(struct bytes *from, int *value)
{
    struct bytes in;
    *value = 0;
    if (!from->size || *from->at != BOOLEAN)
        return 1;
    if (!take(from, &in) || (!IS(in, 0xFF) && !IS(in, 0)))
        return 0;
    *value = *in.at != 0;
    return 1;
}

/* A string of bits that ends with a whole byte, as all of the long ones do. */
static int take_bits(struct bytes *from, struct bytes *in)
{
    if (!take_a(BIT_STRING, from, in) || !in->size || in->at[0])
        return 0;
    in->at++;
    in->size--;
    return 1;
}

/* ---- dates --------------------------------------------------------------- */

int date_set(struct date *d, int year, int month, int day,
             int hour, int minute, int second)
{
    static const unsigned char days[] = { 31, 28, 31, 30, 31, 30,
                                          31, 31, 30, 31, 30, 31 };
    int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    if (year < 1 || month < 1 || month > 12 || day < 1 ||
        day > days[month - 1] + (month == 2 && leap) ||
        hour > 23 || minute > 59 || second > 59)
        return 0;
    d->year = year;
    d->month = month;
    d->day = day;
    /* The days until then, if a year began in March. */
    int y = month < 3 ? year - 1 : year, m = (month + 9) % 12;
    int n = y * 365 + y / 4 - y / 100 + y / 400 + (m * 306 + 5) / 10 + day;
    d->seconds = (long long)(n - 719469) * 86400 +
                 hour * 3600 + minute * 60 + second;
    return 1;
}

/* "261231235959Z", or with the century in front. */
static int take_date(struct bytes *from, struct date *d)
{
    struct bytes in;
    int n[7], kind = take(from, &in), i = kind == UTC_TIME;
    if ((kind != UTC_TIME && kind != TIME) ||
        in.size != (kind == TIME ? 15 : 13) || in.at[in.size - 1] != 'Z')
        return 0;
    for (const unsigned char *s = in.at; i < 7; i++, s += 2) {
        if (s[0] < '0' || s[0] > '9' || s[1] < '0' || s[1] > '9')
            return 0;
        n[i] = (s[0] - '0') * 10 + s[1] - '0';
    }
    if (kind == UTC_TIME)
        n[0] = n[1] < 50 ? 20 : 19;
    return date_set(d, n[0] * 100 + n[1], n[2], n[3], n[4], n[5], n[6]);
}

/* ---- what is in a certificate -------------------------------------------- */

/* One of SHA-2, with nothing or the element NULL behind it. */
static int take_hash(struct bytes *from)
{
    static const unsigned char sha2[] = { 0x60, 0x86, 0x48, 0x01, 0x65,
                                          0x03, 0x04, 0x02 };
    struct bytes in, name;
    if (!take_a(SEQUENCE, from, &in) || !take_a(OBJECT, &in, &name) ||
        (in.size && !IS(in, 5, 0)) || name.size != 9 ||
        memcmp(name.at, sha2, 8) != 0)
        return 0;
    return name.at[8] == 1 ? HASH_256 : name.at[8] == 2 ? HASH_384 :
           name.at[8] == 3 ? HASH_512 : 0;
}

/* RSASSA-PSS says more about itself. Only what TLS has, too: the same hash
 * twice, and a salt of its size. */
static int pss_hash(struct bytes in)
{
    struct bytes part, more, name;
    unsigned salt;
    int hash;
    if (!take_a(SEQUENCE, &in, &part) || in.size ||
        !take_a(OWN_WITH(0), &part, &more) || !(hash = take_hash(&more)) ||
        more.size || !take_a(OWN_WITH(1), &part, &more) ||
        !take_a(SEQUENCE, &more, &in) || more.size ||
        !take_a(OBJECT, &in, &name) ||
        !IS(name, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 1, 1, 8) ||
        take_hash(&in) != hash || in.size ||
        !take_a(OWN_WITH(2), &part, &more) || !take_small(&more, &salt) ||
        more.size || part.size || salt != (unsigned)hash_size(hash))
        return 0;
    return hash;
}

/* What is in the element that names the way of signing. */
static struct scheme read_scheme(struct bytes in)
{
    static const int hashes[] = { HASH_256, HASH_384, HASH_512 };
    struct scheme s = { 0, 0 };
    struct bytes name;
    if (!take_a(OBJECT, &in, &name) || !name.size)
        return s;
    int last = name.at[name.size - 1];
    name.size--;
    if (IS(name, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 4, 3) &&
        last >= 2 && last <= 4 && !in.size) {
        s.hash = hashes[last - 2];              /* ECDSA */
    } else if (IS(name, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 1, 1)) {
        if (last >= 11 && last <= 13 && IS(in, 5, 0)) {
            s.hash = hashes[last - 11];
            s.padding = PADDING_PKCS1;
        } else if (last == 10 && (s.hash = pss_hash(in))) {
            s.padding = PADDING_PSS;
        }
    }
    return s;
}

/* A key of a kind that we don't know is no mistake: then nobody can use it. */
static int read_key(struct certificate *c, struct bytes in)
{
    struct bytes kind, bits, number;
    if (!take_a(SEQUENCE, &in, &kind) || !take_bits(&in, &bits) || in.size)
        return 0;
    c->key = KEY_OTHER;
    c->public = bits;
    if (IS(kind, 6, 7, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 2, 1,
           6, 8, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 3, 1, 7)) {
        c->key = KEY_P256;
    } else if (IS(kind, 6, 7, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 2, 1,
                  6, 5, 0x2B, 0x81, 4, 0, 34)) {
        c->key = KEY_P384;
    } else if (IS(kind, 6, 9, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 1, 1, 1,
                  5, 0)) {
        if (!take_a(SEQUENCE, &bits, &in) || bits.size ||
            !take_a(INTEGER, &in, &number) || !is_number(&number) ||
            number.at[0] & 0x80)
            return 0;
        if (!number.at[0]) {
            number.at++;
            number.size--;
        }
        c->public = number;
        /* Too short is no better than unknown. */
        if (number.size >= RSA_MIN && number.size <= RSA_MAX &&
            number.at[0] & 0x80 && take_small(&in, &c->exponent) && !in.size)
            c->key = KEY_RSA;
    }
    return 1;
}

static int read_uses(struct certificate *c, struct bytes in)
{
    struct bytes list, use;
    c->for_servers = 0;
    if (!take_a(SEQUENCE, &in, &list) || in.size || !list.size)
        return 0;
    while (list.size) {
        if (!take_a(OBJECT, &list, &use))
            return 0;
        if (IS(use, 0x2B, 6, 1, 5, 5, 7, 3, 1))
            c->for_servers = 1;
        if (IS(use, 0x55, 0x1D, 0x25, 0))
            c->for_all = 1;
    }
    return 1;
}

/* What an extension says. `number` is the last one of its name, if that begins
 * as those of the standard do. Returns 0 if it is wrong. */
static int read_extension(struct certificate *c, int number, int critical,
                          struct bytes in)
{
    struct bytes list, part;
    unsigned value;
    switch (number) {
    case 15:                    /* keyUsage */
        if (!take_a(BIT_STRING, &in, &part) || in.size || part.size < 2 ||
            part.size > 3 || part.at[0] > 7)
            return 0;
        c->usage = part.at[1];
        return 1;
    case 17:                    /* subjectAltName */
        return take_a(SEQUENCE, &in, &c->names) && !in.size && c->names.size;
    case 19:                    /* basicConstraints */
        if (!take_a(SEQUENCE, &in, &list) || in.size)
            return 0;
        if (!take_flag(&list, &c->is_ca))
            return 0;
        if (list.size) {
            if (!c->is_ca || !take_small(&list, &value) || list.size)
                return 0;
            c->path = value < 100 ? (int)value : 100;
        }
        return !c->is_ca || critical;
    case 30:                    /* nameConstraints */
        if (!take_a(SEQUENCE, &in, &list) || in.size || !list.size ||
            (take_a(OWN_WITH(0), &list, &c->allowed) && !c->allowed.size) ||
            (take_a(OWN_WITH(1), &list, &c->denied) && !c->denied.size))
            return 0;
        return !list.size;
    case 37:                    /* extKeyUsage */
        return read_uses(c, in);
    case 32:                    /* certificatePolicies: we want none */
        return 1;
    }
    if (critical)
        c->unknown = 1;
    return 1;
}

static int read_extensions(struct certificate *c, struct bytes in)
{
    struct bytes list, one, name, value;
    unsigned long long seen = 0;
    if (!take_a(SEQUENCE, &in, &list) || in.size || !list.size)
        return 0;
    while (list.size) {
        int critical = 0, number = -1;
        if (!take_a(SEQUENCE, &list, &one) || !take_a(OBJECT, &one, &name))
            return 0;
        if (!take_flag(&one, &critical) ||
            !take_a(BYTE_STRING, &one, &value) || one.size)
            return 0;
        if (name.size == 3 && name.at[0] == 0x55 && name.at[1] == 0x1D &&
            name.at[2] < 64) {
            number = name.at[2];
            if (seen >> number & 1)
                return 0;
            seen |= 1ull << number;
        }
        if (!read_extension(c, number, critical, value))
            return 0;
    }
    /* Who can sign certificates is a CA, and the other way round. */
    return c->usage < 0 || !(c->usage & 4) == !c->is_ca;
}

int certificate_read(struct certificate *c, const void *bytes, size_t n)
{
    struct bytes all = { bytes, n }, in, kind, again, t, part;
    unsigned version;
    memset(c, 0, sizeof(*c));
    c->path = c->usage = -1;
    c->for_servers = 1;
    if (!take_a(SEQUENCE, &all, &in) || all.size ||
        !take_whole(SEQUENCE, &in, &c->signed_part) ||
        !take_a(SEQUENCE, &in, &kind) || !take_bits(&in, &c->signature) ||
        in.size)
        return 0;
    c->scheme = read_scheme(kind);

    all = c->signed_part;
    take(&all, &t);
    if (!take_a(OWN_WITH(0), &t, &part) || !take_small(&part, &version) ||
        part.size || version != 2 ||            /* that is 3 */
        !take_a(INTEGER, &t, &part) || !is_number(&part) ||
        !take_a(SEQUENCE, &t, &again) || !bytes_equal(&kind, &again) ||
        !take_whole(SEQUENCE, &t, &c->issuer) ||
        !take_a(SEQUENCE, &t, &part) || !take_date(&part, &c->from) ||
        !take_date(&part, &c->until) || part.size ||
        !take_whole(SEQUENCE, &t, &c->subject) ||
        !take_a(SEQUENCE, &t, &part) || !read_key(c, part))
        return 0;
    take_a(OWN(1), &t, &part);          /* two that nobody uses any more */
    take_a(OWN(2), &t, &part);
    if (t.size && (!take_a(OWN_WITH(3), &t, &part) || t.size ||
                   !read_extensions(c, part)))
        return 0;
    return 1;
}

/* ---- names --------------------------------------------------------------- */

#define NAME_MAIL    1          /* the kinds in subjectAltName */
#define NAME_DNS     2
#define NAME_ORDINARY 4         /* as that of the subject */
#define NAME_URI     6
#define NAME_ADDRESS 7

/* "www.example.com", or "*.example.com"; not what else may be in there. */
static int is_dns_name(const struct bytes *b)
{
    const unsigned char *s = b->at, *end = s + b->size;
    int label = 0;
    if (b->size > 253)
        return 0;
    if (b->size > 2 && s[0] == '*' && s[1] == '.')
        s += 2;
    for (; s < end; s++) {
        char c = lower((char)*s);
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')
            label++;
        else if (c == '.' && label && label < 64)
            label = 0;
        else
            return 0;
    }
    return label && label < 64;
}

static int has_dot(const unsigned char *s, size_t n)
{
    while (n && *s != '.') {
        s++;
        n--;
    }
    return n != 0;
}

/* The same, whether with small or capital letters? */
static int same_letters(const unsigned char *a, const unsigned char *b,
                        size_t n)
{
    for (size_t i = 0; i < n; i++)
        if (lower((char)a[i]) != lower((char)b[i]))
            return 0;
    return 1;
}

static unsigned address_in(const struct bytes *b)
{
    return (unsigned)b->at[0] << 24 | b->at[1] << 16 | b->at[2] << 8 | b->at[3];
}

int certificate_names(const struct certificate *c, const char *host)
{
    struct bytes list = c->names, name;
    unsigned ip;
    int address = net_address(host, &ip), kind;
    size_t n = strlen(host);
    if (n && host[n - 1] == '.')
        n--;                    /* "example.com." is the same */
    while (list.size && (kind = take(&list, &name))) {
        if (address) {
            if (kind == OWN(NAME_ADDRESS) && name.size == 4 &&
                address_in(&name) == ip)
                return 1;
            continue;
        }
        if (kind != OWN(NAME_DNS) || !is_dns_name(&name))
            continue;
        const unsigned char *s = (const unsigned char *)host;
        size_t left = n;
        if (*name.at == '*') {
            /* For exactly one label, and never for all in ".com". */
            const char *dot = strchr(host, '.');
            name.at++;
            name.size--;
            if (!dot || dot == host ||
                !has_dot(name.at + 1, name.size - 1))
                continue;
            s = (const unsigned char *)dot;
            left = n - (size_t)(dot - host);
        }
        if (left == name.size && same_letters(s, name.at, left))
            return 1;
    }
    return 0;
}

/* ---- name constraints ---------------------------------------------------- */

/* A CA can be one for some names only. What can't be compared for certain is
 * refused: limits for mail, for example, if there is a mail address. */

/* An address and which bits of it count: the first ones. */
static int is_address_limit(const struct bytes *b)
{
    size_t half = b->size / 2, i = half;
    if (b->size != 8 && b->size != 32)
        return 0;
    while (i < b->size && b->at[i] == 0xFF)
        i++;
    /* In the byte where that changes, only ones may follow a zero. */
    unsigned rest = i < b->size ? 0xFFu ^ b->at[i] : 0;
    if (rest & (rest + 1))
        return 0;
    for (i++; i < b->size; i++)
        if (b->at[i])
            return 0;
    return 1;
}

/* All that ends like this, or all of them if it is empty. A dot in front isn't
 * in the standard, but somebody who writes it means what is below. */
static int is_dns_limit(const struct bytes *b)
{
    struct bytes in = *b;
    if (in.size > 1 && *in.at == '.') {
        in.at++;
        in.size--;
    }
    return !in.size || (*in.at != '*' && is_dns_name(&in));
}

static int dns_within(struct bytes name, struct bytes limit, int denied)
{
    int below = limit.size && *limit.at == '.';
    if (below) {
        limit.at++;
        limit.size--;
    }
    if (!limit.size)
        return 1;
    if (denied && *name.at == '*') {    /* "*.a.b" is also c.a.b */
        size_t i = 0;
        while (i < limit.size && limit.at[i] != '.')
            i++;
        if (limit.size - i == name.size - 1 &&
            same_letters(limit.at + i, name.at + 1, name.size - 1))
            return 1;
    }
    if (name.size < limit.size ||
        !same_letters(name.at + name.size - limit.size, limit.at, limit.size))
        return 0;
    return name.size == limit.size ? denied || !below
                                   : name.at[name.size - limit.size - 1] == '.';
}

/* Is all of the name within the limit, or if that is denied, anything of it?
 * -1 if nobody can say. */
static int within(int kind, struct bytes name, struct bytes limit, int denied)
{
    struct bytes in;
    if (kind == NAME_DNS)
        return is_dns_name(&name) ? dns_within(name, limit, denied) : -1;
    if (kind == NAME_ADDRESS) {
        if (name.size != 4 && name.size != 16)
            return -1;
        if (limit.size != name.size * 2)
            return 0;
        for (size_t i = 0; i < name.size; i++)
            if ((name.at[i] ^ limit.at[i]) & limit.at[name.size + i])
                return 0;
        return 1;
    }
    /* There are several ways to write the same one, so one that looks different
     * may still be denied. */
    if (kind != NAME_ORDINARY || denied || !take_a(SEQUENCE, &name, &in) ||
        name.size || !take_a(SEQUENCE, &limit, &name) || limit.size)
        return -1;
    return in.size >= name.size && memcmp(in.at, name.at, name.size) == 0;
}

/* Compare the name that it is at with the next limit. 0 if that can't be. */
static int compare(struct comparison *n)
{
    struct bytes one, limit;
    int kind;
    if (!take_a(SEQUENCE, &n->limits, &one) || !(kind = take(&one, &limit)) ||
        one.size)
        return 0;
    kind &= 31;
    if ((kind == NAME_ADDRESS && !is_address_limit(&limit)) ||
        (kind == NAME_DNS && !is_dns_limit(&limit)))
        return 0;
    if (kind != n->kind)
        return 1;
    int is = within(kind, n->name, limit, n->denied);
    n->any = 1;
    n->inside |= is;
    return is >= 0;
}

static int is_empty(const struct bytes *name)
{
    return name->size <= 2;     /* a SEQUENCE of nothing */
}

/* ---- signatures ---------------------------------------------------------- */

int certificate_check(struct check *k, const struct certificate *c,
                      const struct scheme *s, const unsigned char *digest,
                      const struct bytes *signature)
{
    if (!s->hash || c->key == KEY_OTHER || (c->key == KEY_RSA) != !!s->padding)
        return 0;
    if (c->key == KEY_RSA)
        check_rsa(k, c->public.at, c->public.size, c->exponent, s->hash,
                  digest, s->padding, signature->at, signature->size);
    else
        check_ecdsa(k, c->key == KEY_P256 ? GROUP_P256 : GROUP_P384,
                    c->public.at, c->public.size,
                    digest, (size_t)hash_size(s->hash),
                    signature->at, signature->size);
    return 1;
}

/* ---- the way to a root --------------------------------------------------- */

/* The numbers of TLS for what is wrong. */
#define BAD_CERTIFICATE 42
#define UNSUPPORTED     43
#define EXPIRED         45
#define UNKNOWN_CA      48
#define OUR_FAULT       80

/* A name is compared with every limit, and there can be thousands of both. So
 * many letters in one step, and all together: */
#define LETTERS_STEP 16384
#define LETTERS_MOST 8000000
#define HOUR        3600

void chain_begin(struct chain *c, const char *host, const struct date *now)
{
    memset(c, 0, offsetof(struct chain, given));
    c->host = host;
    c->now = *now;
    /* The first place on Earth where it is that late is 14 hours before London,
     * the last one 12 behind it. */
    c->earliest = now->seconds - 14 * HOUR;
    c->latest = now->seconds + 12 * HOUR;
    c->count = c->read = c->deep = c->tries = c->how_deep = 0;
    c->no_memory = 0;
    c->root_bytes = 0;
    c->by = 0;
    c->alert = UNKNOWN_CA;
    snprintf(c->why, sizeof(c->why),
             "nobody whom OctoOS knows vouches for its certificate");
}

void chain_add(struct chain *c, const void *bytes, size_t n)
{
    struct bytes b = { bytes, n };
    if (c->count < CHAIN_MOST)
        c->given[c->count++] = b;
}

void chain_end(struct chain *c)
{
    roots_leave(c);
    free(c->root_bytes);
    c->root_bytes = 0;
}

/* Keep what is wrong with the way that led furthest. */
static int wrong(struct chain *c, int alert, const char *why)
{
    if (c->deep >= c->how_deep) {
        c->how_deep = c->deep;
        c->alert = alert;
        snprintf(c->why, sizeof(c->why), "%s", why);
    }
    return 0;
}

static int is_valid_now(struct chain *c, const struct certificate *one,
                        const char *whose)
{
    int ended = one->until.seconds < c->earliest;
    const struct date *d = ended ? &one->until : &one->from, *n = &c->now;
    char why[sizeof(c->why)];
    if (!ended && d->seconds <= c->latest)
        return 1;
    snprintf(why, sizeof(why), "%s %s on %d-%d%d-%d%d "
             "(today is %d-%d%d-%d%d by this computer's clock)", whose,
             ended ? "ended" : "begins only",
             d->year, d->month / 10, d->month % 10, d->day / 10, d->day % 10,
             n->year, n->month / 10, n->month % 10, n->day / 10, n->day % 10);
    return wrong(c, ended ? EXPIRED : BAD_CERTIFICATE, why);
}

/* For whom the certificate is, if it isn't for this host. */
static int is_for_others(struct chain *c, const struct certificate *own)
{
    struct bytes list = own->names, name;
    char why[sizeof(c->why)], first[80] = "";
    int kind;
    while (list.size && !*first && (kind = take(&list, &name)))
        if (kind == OWN(NAME_DNS) && is_dns_name(&name) &&
            name.size < sizeof(first)) {
            memcpy(first, name.at, name.size);
            first[name.size] = '\0';
        }
    snprintf(why, sizeof(why), "its certificate is for %s%s",
             *first ? first : "somebody else", list.size ? " and others" : "");
    return wrong(c, BAD_CERTIFICATE, why);
}

/* The server's own certificate, before anybody asks who vouches for it. */
static int own_is_right(struct chain *c, const struct certificate *own)
{
    if (!certificate_names(own, c->host))
        return is_for_others(c, own);
    if (!is_valid_now(c, own, "its certificate"))
        return 0;
    if (own->is_ca || !own->for_servers || own->allowed.at || own->denied.at ||
        (own->usage >= 0 && !(own->usage & 0x80)))
        return wrong(c, UNSUPPORTED, "its certificate isn't one for a server");
    if (own->unknown)
        return wrong(c, UNSUPPORTED,
                     "its certificate has a condition that OctoOS doesn't "
                     "know");
    if (own->key == KEY_OTHER)
        return wrong(c, UNSUPPORTED, "its certificate has a key that is too "
                     "short, or of a kind that OctoOS doesn't know");
    return 1;
}

static int own_issue(const struct certificate *c)
{
    return bytes_equal(&c->subject, &c->issuer);
}

/* Is c->by one who may sign the last certificate on the way? */
static int may_sign(struct chain *c)
{
    const struct certificate *by = c->by;
    int between = 0;
    if (!c->way[c->deep].c->scheme.hash)
        return wrong(c, UNSUPPORTED, "a certificate is signed in a way that "
                     "OctoOS doesn't know");
    if (!is_valid_now(c, by, "a certificate that vouches for it"))
        return 0;
    for (int i = 1; i <= c->deep; i++)
        between += !own_issue(c->way[i].c);
    if (!by->is_ca || (by->path >= 0 && between > by->path) ||
        !(by->for_servers || by->for_all) || is_empty(&by->subject))
        return wrong(c, BAD_CERTIFICATE,
                     "whoever vouches for its certificate may not do that");
    if (by->unknown || by->key == KEY_OTHER)
        return wrong(c, UNSUPPORTED, "a certificate that vouches for it has "
                     "something that OctoOS doesn't know");
    return 1;
}

/* Go to the next name of all that c->by has to vouch for. 0 if there is none,
 * -1 if it can't be read. */
static int next_name(struct chain *c)
{
    struct comparison *n = &c->names;
    n->denied = n->any = n->inside = 0;
    n->limits = c->by->allowed;
    while (!n->left.size) {
        if (++n->whose > c->deep)
            return 0;
        const struct certificate *one = c->way[n->whose].c;
        if (n->whose && own_issue(one))
            continue;
        n->left = one->names;
        if (!is_empty(&one->subject)) {
            n->name = one->subject;
            n->kind = NAME_ORDINARY;
            return 1;
        }
    }
    int kind = take(&n->left, &n->name);
    n->kind = kind & 31;
    return kind ? 1 : -1;
}

/* May c->by vouch for all of them? 1, 0 or CRYPTO_BUSY. */
static int names_step(struct chain *c)
{
    struct comparison *n = &c->names;
    size_t letters = 0;
    for (; letters < LETTERS_STEP; letters += 8) {
        size_t left = n->limits.size;
        if (left) {
            if (!compare(n))
                return 0;
            letters += n->name.size + left - n->limits.size;
        } else if (n->denied ? n->inside : n->any && !n->inside) {
            return 0;
        } else if (n->whose >= 0 && !n->denied) {
            n->denied = 1;
            n->any = n->inside = 0;
            n->limits = c->by->denied;
        } else {
            int is = next_name(c);
            if (is <= 0)
                return !is;
        }
    }
    c->letters += letters;
    return CRYPTO_BUSY;
}

/* Go on with somebody else of the same name. */
static void try_next(struct chain *c)
{
    c->state = c->by == &c->root ? NEXT_ROOT : NEXT_SENT;
    free(c->root_bytes);
    c->root_bytes = 0;
}

static void give_up(struct chain *c, const char *why)
{
    c->how_deep = c->deep;
    wrong(c, BAD_CERTIFICATE, why);
    c->state = BAD;
}

static void names(struct chain *c)
{
    int limited = c->by->allowed.at || c->by->denied.at;
    int right = limited ? names_step(c) : 1;
    if (right == CRYPTO_BUSY) {
        if (c->letters > LETTERS_MOST)
            give_up(c, "there are too many names to check in its certificates");
    } else if (!right) {
        wrong(c, BAD_CERTIFICATE, "whoever vouches for its certificate may not "
                                  "do that for this name");
        try_next(c);
    } else if (c->tries++ == CHAIN_TRIES) {
        give_up(c, "it has too many certificates to check");
    } else {
        hash_begin(&c->hash, c->way[c->deep].c->scheme.hash);
        c->hashed = 0;
        c->state = DIGEST;
    }
}

static void try_this(struct chain *c)
{
    if (!may_sign(c)) {
        try_next(c);
        return;
    }
    c->names = (struct comparison){ .whose = -1 };
    c->state = NAMES;
    names(c);
}

static void read_next(struct chain *c)
{
    struct certificate *one = &c->sent[c->read];
    int fine = c->read < c->count &&
               certificate_read(one, c->given[c->read].at,
                                c->given[c->read].size);
    if (!c->read && !fine) {
        wrong(c, BAD_CERTIFICATE, c->count ? "its certificate can't be read"
                                           : "it has no certificate");
        c->state = BAD;
        return;
    }
    if (!fine)
        one->subject.size = 0;  /* perhaps nobody needs it */
    if (++c->read < c->count)
        return;
    c->way[0].c = &c->sent[0];
    c->way[0].next = 0;
    c->state = own_is_right(c, &c->sent[0]) ? NEXT_ROOT : BAD;
}

static void next_root(struct chain *c)
{
    int found = roots_find(c, &c->way[c->deep].c->issuer, &c->way[c->deep].next,
                           &c->root, &c->root_bytes);
    if (found == CRYPTO_BUSY)
        return;
    if (found < 0) {
        c->how_deep = c->deep;
        c->no_memory = found == ROOTS_NO_MEMORY;
        wrong(c, OUR_FAULT, roots_error());
        c->state = BAD;
    } else if (found) {
        c->by = &c->root;
        try_this(c);
    } else {
        c->way[c->deep].next = 1;       /* the first is the server's own */
        c->state = NEXT_SENT;
    }
}

static int on_the_way(const struct chain *c, const struct certificate *one)
{
    for (int i = 0; i <= c->deep; i++)
        if (c->way[i].c == one)
            return 1;
    return 0;
}

static void next_sent(struct chain *c)
{
    const struct certificate *last = c->way[c->deep].c;
    int full = c->deep == CHAIN_DEEP - 1;
    while (!full && c->way[c->deep].next < c->count) {
        const struct certificate *one = &c->sent[c->way[c->deep].next++];
        if (bytes_equal(&one->subject, &last->issuer) && !on_the_way(c, one)) {
            c->by = one;
            try_this(c);
            return;
        }
    }
    if (!c->deep)
        c->state = BAD;
    else
        c->deep--;
}

static void digest(struct chain *c)
{
    const struct certificate *last = c->way[c->deep].c;
    unsigned char result[HASH_MAX];
    size_t n = last->signed_part.size - c->hashed;
    if (n) {
        n = n < 4096 ? n : 4096;
        hash_add(&c->hash, last->signed_part.at + c->hashed, n);
        c->hashed += n;
        return;
    }
    hash_end(&c->hash, result);
    if (certificate_check(&c->check, c->by, &last->scheme, result,
                          &last->signature)) {
        c->state = SIGNATURE;
    } else {
        wrong(c, BAD_CERTIFICATE, "a signature on its certificate is wrong");
        try_next(c);
    }
}

static void signature(struct chain *c)
{
    int right = check_step(&c->check);
    if (right == CRYPTO_BUSY)
        return;
    if (!right) {
        wrong(c, BAD_CERTIFICATE, "a signature on its certificate is wrong");
        try_next(c);
    } else if (c->by == &c->root) {
        c->state = GOOD;
    } else {
        c->way[++c->deep].c = c->by;
        c->way[c->deep].next = 0;
        c->state = NEXT_ROOT;
    }
}

int chain_step(struct chain *c)
{
    switch (c->state) {
    case READ:      read_next(c);  break;
    case NEXT_ROOT: next_root(c);  break;
    case NEXT_SENT: next_sent(c);  break;
    case NAMES:     names(c);      break;
    case DIGEST:    digest(c);     break;
    case SIGNATURE: signature(c);  break;
    default:        break;
    }
    return c->state == GOOD ? 1 : c->state == BAD ? 0 : CRYPTO_BUSY;
}
