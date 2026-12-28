#include "fatname.h"
#include "string.h"

/* Where a part keeps its characters. */
static const uint8_t part_at[PART_CHARS] = {
    1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30
};

#define PART_LAST 0x40          /* in a part's number: the end of the name */

static uint16_t capital(uint16_t c)
{
    return c >= 'a' && c <= 'z' ? (uint16_t)(c - 'a' + 'A') : c;
}

/* ---- names --------------------------------------------------------------- */

int name_set(struct name *n, const char *text, uint32_t len)
{
    if (len > NAME_LEN)
        return -1;
    n->len = (int)len;
    for (uint32_t i = 0; i < len; i++)
        n->text[i] = (uint8_t)text[i];
    return 0;
}

static int can_be_typed(uint16_t c)
{
    return c >= ' ' && c <= '~' && c != '/';
}

int name_ok(const struct name *n)
{
    for (int i = 0; i < n->len; i++)
        if (!can_be_typed(n->text[i]) || strchr("\"*:<>?\\|", n->text[i]))
            return 0;
    /* Other systems drop dots and spaces at the end. */
    return n->len && n->text[n->len - 1] != '.' && n->text[n->len - 1] != ' ';
}

int name_is_dots(const struct name *n)
{
    return (n->len == 1 || n->len == 2) && n->text[0] == '.' &&
           n->text[n->len - 1] == '.';
}

int name_equal(const struct name *a, const struct name *b)
{
    if (a->len != b->len)
        return 0;
    for (int i = 0; i < a->len; i++)
        if (capital(a->text[i]) != capital(b->text[i]))
            return 0;
    return 1;
}

int name_equal_text(const struct name *n, const char *text)
{
    for (int i = 0; i < n->len; i++)
        if (!text[i] || capital(n->text[i]) != capital((uint8_t)text[i]))
            return 0;
    return !text[n->len];
}

void name_show(const struct name *long_name, const struct dirent *d,
               char *out)
{
    int i;
    for (i = 0; i < long_name->len && can_be_typed(long_name->text[i]); i++)
        out[i] = (char)long_name->text[i];
    out[i] = '\0';
    if (!i || i < long_name->len || name_is_dots(long_name))
        short_show(d, out);
}

/* One half of a short name. A byte that can't be typed becomes a colon,
 * which no name contains, and two hex digits. */
static char *show_half(const uint8_t *raw, int len, int small, char *out)
{
    while (len > 0 && raw[len - 1] == ' ')
        len--;
    for (int i = 0; i < len; i++) {
        uint8_t c = raw[i];
        if (!can_be_typed(c) || (c == ' ' && i == 0)) {
            *out++ = ':';
            *out++ = "0123456789abcdef"[c >> 4];
            *out++ = "0123456789abcdef"[c & 0x0F];
        } else {
            *out++ = (char)(small && c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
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

static int fits_short(uint16_t c)
{
    return c != ' ' && can_be_typed(c) && !strchr("\"*+,.:;<=>?[\\]|", c);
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
        d->name[half * 8 + k++] = (uint8_t)capital(c);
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
            out[n++] = fits_short(*from) ? (uint8_t)capital(*from) : '_';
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
