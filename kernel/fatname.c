#include "fatname.h"
#include "string.h"
#include "utf8.h"

/* Where a part keeps its characters. */
static const uint8_t part_at[PART_CHARS] = {
    1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
};

#define PART_LAST 0x40          /* in a part's number: the end of the name */

/*
 * What the bytes from 0x80 on mean in a short name. That depends on the
 * country whose DOS, Windows or Linux has made it, and nothing on the disk
 * says so. This is code page 850, for Western Europe, which mtools and
 * fsck.fat take them for as well. Where 437, that of the USA, has Latin
 * letters, they are the same.
 */
static const uint16_t cp850[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7,
    0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9,
    0x00FF, 0x00D6, 0x00DC, 0x00F8, 0x00A3, 0x00D8, 0x00D7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA,
    0x00BF, 0x00AE, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x00C1, 0x00C2, 0x00C0,
    0x00A9, 0x2563, 0x2551, 0x2557, 0x255D, 0x00A2, 0x00A5, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x00E3, 0x00C3,
    0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x00A4,
    0x00F0, 0x00D0, 0x00CA, 0x00CB, 0x00C8, 0x0131, 0x00CD, 0x00CE,
    0x00CF, 0x2518, 0x250C, 0x2588, 0x2584, 0x00A6, 0x00CC, 0x2580,
    0x00D3, 0x00DF, 0x00D4, 0x00D2, 0x00F5, 0x00D5, 0x00B5, 0x00FE,
    0x00DE, 0x00DA, 0x00DB, 0x00D9, 0x00FD, 0x00DD, 0x00AF, 0x00B4,
    0x00AD, 0x00B1, 0x2017, 0x00BE, 0x00B6, 0x00A7, 0x00F7, 0x00B8,
    0x00B0, 0x00A8, 0x00B7, 0x00B9, 0x00B3, 0x00B2, 0x25A0, 0x00A0,
};

/* ---- names --------------------------------------------------------------- */

int name_set(struct name *n, const char *text, uint32_t len)
{
    n->len = 0;
    while (len) {
        uint32_t c;
        uint32_t used = (uint32_t)utf8_get(text, len, &c);
        if (!used)
            return NAME_NOT_UTF8;
        if (n->len + 1 + (c > 0xFFFF) > NAME_LEN)
            return NAME_TOO_LONG;
        if (c > 0xFFFF) {       /* takes a pair in UTF-16 */
            c -= 0x10000;
            n->text[n->len++] = (uint16_t)(0xD800 | c >> 10);
            c = 0xDC00 | (c & 0x3FF);
        }
        n->text[n->len++] = (uint16_t)c;
        text += used;
        len -= used;
    }
    return 0;
}

static int can_be_typed(uint16_t c)
{
    return utf8_plain(c) && c != '/';   /* no half of a pair is plain */
}

/* strchr for a character that may be more than a char. */
static int is_one_of(const char *set, uint16_t c)
{
    return c && c < 0x80 && strchr(set, c);
}

int name_ok(const struct name *n)
{
    for (int i = 0; i < n->len; i++)
        if (!can_be_typed(n->text[i]) || is_one_of("\"*:<>?\\|", n->text[i]))
            return 0;
    /* Other systems drop dots and spaces at the end. */
    return n->len && n->text[n->len - 1] != '.' && n->text[n->len - 1] != ' ';
}

int name_is_dots(const struct name *n)
{
    return (n->len == 1 || n->len == 2) && n->text[0] == '.' &&
           n->text[n->len - 1] == '.';
}

static int same_char(uint16_t a, uint32_t b)
{
    if (a == b)
        return SAME;
    if (utf8_small(a) != utf8_small(b))
        return 0;
    return a < 0x80 ? SAME : ALIKE;
}

int name_same(const struct name *a, const struct name *b)
{
    int same = SAME;
    if (a->len != b->len)
        return 0;
    for (int i = 0; i < a->len && same; i++) {
        int s = same_char(a->text[i], b->text[i]);
        if (s < same)
            same = s;
    }
    return same;
}

int name_same_text(const struct name *n, const char *text)
{
    struct name other;
    return name_set(&other, text, strlen(text)) == 0 ? name_same(n, &other)
                                                     : 0;
}

void name_show(const struct name *long_name, const struct dirent *d,
               char *out)
{
    int i;
    char *end = out;
    for (i = 0; i < long_name->len && can_be_typed(long_name->text[i]) &&
                end - out <= LONGEST_SHOWN; i++)
        end += utf8_put(long_name->text[i], end);
    *end = '\0';
    if (!i || i < long_name->len || end - out > LONGEST_SHOWN ||
        name_is_dots(long_name))
        short_show(d, out);
}

/* One half of a short name. A byte that can't be typed becomes a colon,
 * which no name contains, and two hex digits. */
static char *show_half(const uint8_t *raw, int len, int small, char *out)
{
    while (len > 0 && raw[len - 1] == ' ')
        len--;
    for (int i = 0; i < len; i++) {
        uint8_t b = raw[i];
        uint16_t c = b < 0x80 ? b : cp850[b - 0x80];
        if (!can_be_typed(c) || (c == ' ' && i == 0)) {
            *out++ = ':';
            *out++ = "0123456789abcdef"[b >> 4];
            *out++ = "0123456789abcdef"[b & 0x0F];
        } else {
            out += utf8_put(small ? utf8_small(c) : c, out);
        }
    }
    return out;
}

void short_show(const struct dirent *d, char *out)
{
    uint8_t raw[11];
    memcpy(raw, d->name, 11);
    if (raw[0] == 0x05)         /* stands for E5, which means deleted */
        raw[0] = 0xE5;

    out = show_half(raw, 8, d->small & SMALL_BASE, out);
    *out = '.';
    char *end = show_half(raw + 8, 3, d->small & SMALL_EXT, out + 1);
    *(end > out + 1 ? end : out) = '\0';
}

/* ---- short names --------------------------------------------------------- */

static uint8_t capital(uint16_t c)
{
    return (uint8_t)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
}

static int fits_short(uint16_t c)
{
    return c > ' ' && c < 0x7F && !is_one_of("\"*+,./:;<=>?[\\]|", c);
}

int short_from_name(const struct name *n, struct dirent *d, int *exact)
{
    int half = 0, k = 0;        /* half 1 is the extension */
    int small[2] = { 0, 0 }, big[2] = { 0, 0 };

    memset(d->name, ' ', 11);
    for (int i = 0; i < n->len; i++) {
        uint16_t c = n->text[i];
        if (c == '.' && half == 0 && i > 0 && i < n->len - 1) {
            half = 1;
            k = 0;
            continue;
        }
        if (!fits_short(c) || k == (half ? 3 : 8))
            return 0;
        if (c >= 'a' && c <= 'z')
            small[half] = 1;
        if (c >= 'A' && c <= 'Z')
            big[half] = 1;
        d->name[half * 8 + k++] = capital(c);
    }
    *exact = !(small[0] && big[0]) && !(small[1] && big[1]);
    d->small = 0;
    if (*exact)
        d->small = (uint8_t)((small[0] ? SMALL_BASE : 0) |
                             (small[1] ? SMALL_EXT : 0));
    return n->len > 0;
}

/* Copy up to max characters that a short name can have. */
static int squeeze(const uint16_t *from, const uint16_t *end, uint8_t *out,
                   int max)
{
    int n = 0;
    for (; from < end && n < max; from++)
        if (*from != ' ' && *from != '.')
            out[n++] = fits_short(*from) ? capital(*from) : '_';
    return n;
}

void alias_make(const struct name *n, uint32_t number, struct dirent *d)
{
    const uint16_t *start = n->text, *end = n->text + n->len, *dot = end;
    int digits = 1;
    for (uint32_t v = number; v >= 10; v /= 10)
        digits++;

    /* A dot at the front doesn't begin an extension. */
    while (start < end && (*start == '.' || *start == ' '))
        start++;
    for (const uint16_t *p = start; p < end; p++)
        if (*p == '.')
            dot = p;

    memset(d->name, ' ', 11);
    int len = squeeze(start, dot, d->name, 7 - digits);
    if (!len)
        d->name[len++] = '_';
    squeeze(dot, end, d->name + 8, 3);
    d->name[len] = '~';
    for (; digits; digits--, number /= 10)
        d->name[len + digits] = (uint8_t)('0' + number % 10);
    d->small = 0;
}

uint32_t alias_number(const struct dirent *d)
{
    uint32_t number = 0, unit = 1;
    int i = 7;
    while (i > 0 && d->name[i] == ' ')
        i--;
    for (; i > 0 && d->name[i] >= '0' && d->name[i] <= '9'; i--) {
        number += (uint32_t)(d->name[i] - '0') * unit;
        unit *= 10;
    }
    return d->name[i] == '~' ? number : 0;
}

/* ---- the parts of a long name --------------------------------------------- */

static uint8_t checksum(const struct dirent *d)
{
    uint8_t sum = 0;
    for (int i = 0; i < 11; i++)
        sum = (uint8_t)((sum << 7 | sum >> 1) + d->name[i]);
    return sum;
}

int parts_needed(const struct name *n)
{
    return (n->len + PART_CHARS - 1) / PART_CHARS;
}

void part_make(const struct name *n, int i, const struct dirent *file,
               struct dirent *part)
{
    uint8_t *raw = (uint8_t *)part;
    memset(raw, 0, sizeof(*part));
    raw[0] = (uint8_t)(i | (i == parts_needed(n) ? PART_LAST : 0));
    raw[11] = ATTR_LFN;
    raw[13] = checksum(file);
    for (int k = 0; k < PART_CHARS; k++) {
        /* A zero after the name, and then all ones. */
        int from = (i - 1) * PART_CHARS + k;
        uint16_t c = from < n->len ? n->text[from]
                                   : from == n->len ? 0 : 0xFFFF;
        raw[part_at[k]] = (uint8_t)c;
        raw[part_at[k] + 1] = (uint8_t)(c >> 8);
    }
}

void parts_begin(struct part_reader *r)
{
    r->bad = 1;                 /* until the first part comes */
}

void parts_add(struct part_reader *r, const struct dirent *part,
               struct name *n)
{
    const uint8_t *raw = (const uint8_t *)part;
    int i = raw[0] & ~PART_LAST;
    if (raw[0] & PART_LAST) {
        r->bad = i == 0 || i > MAX_PARTS;
        r->next = i;
        r->sum = raw[13];
        n->len = i * PART_CHARS;
    }
    if (r->bad || i == 0 || i != r->next || raw[13] != r->sum) {
        r->bad = 1;
        return;
    }
    r->next--;
    for (int k = 0; k < PART_CHARS; k++)
        n->text[(i - 1) * PART_CHARS + k] =
            (uint16_t)(raw[part_at[k]] | raw[part_at[k] + 1] << 8);
}

void parts_end(struct part_reader *r, const struct dirent *file,
               struct name *n)
{
    int len = 0;
    if (!r->bad && r->next == 0 && r->sum == checksum(file))
        while (len < n->len && n->text[len])
            len++;
    n->len = len <= NAME_LEN ? len : 0;
}
