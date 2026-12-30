#include "utf8.h"

/* The programs link this file too: see user/lib.h. */

int utf8_rest(uint8_t c)
{
    return c < 0xC2 ? 0 : c < 0xE0 ? 1 : c < 0xF0 ? 2 : c < 0xF5 ? 3 : 0;
}

int utf8_get(const char *s, uint32_t max, uint32_t *c)
{
    static const uint32_t least[4] = { 0, 0x80, 0x800, 0x10000 };
    uint8_t first = (uint8_t)*s;
    int rest = utf8_rest(first);
    uint32_t v = rest ? first & (0x3Fu >> rest) : first;

    if ((!rest && first >= 0x80) || (uint32_t)rest >= max)
        return 0;
    for (int i = 1; i <= rest; i++) {
        if ((s[i] & 0xC0) != 0x80)
            return 0;
        v = v << 6 | (s[i] & 0x3Fu);
    }
    /* Nor in more bytes than it needs, or one half of a pair in UTF-16. */
    if (v < least[rest] || v > 0x10FFFF || (v >= 0xD800 && v < 0xE000))
        return 0;
    *c = v;
    return rest + 1;
}

int utf8_put(uint32_t c, char *out)
{
    int rest = c < 0x80 ? 0 : c < 0x800 ? 1 : c < 0x10000 ? 2 : 3;
    out[0] = (char)(rest ? 0xF0u << (3 - rest) | c >> 6 * rest : c);
    for (int i = 1; i <= rest; i++)
        out[i] = (char)(0x80 | (c >> 6 * (rest - i) & 0x3F));
    return rest + 1;
}

int utf8_count(const char *s)
{
    int n = 0;
    for (; *s; s++)
        n += (*s & 0xC0) != 0x80;
    return n;
}

int utf8_mark(const char *s, uint32_t size)
{
    return size >= 3 && s[0] == '\xEF' && s[1] == '\xBB' && s[2] == '\xBF' ? 3
                                                                          : 0;
}

int utf8_plain(uint32_t c)
{
    static const uint16_t ranges[][2] = {
        { 0x0020, 0x007E }, { 0x00A0, 0x00AC }, { 0x00AE, 0x0239 },
        { 0x023B, 0x023D }, { 0x0241, 0x02FF }, { 0x0370, 0x0377 },
        { 0x037A, 0x037F }, { 0x0384, 0x038A }, { 0x038C, 0x038C },
        { 0x038E, 0x03A1 }, { 0x03A3, 0x0482 }, { 0x048A, 0x052F },
        { 0x0531, 0x0556 }, { 0x0559, 0x058A }, { 0x10D0, 0x10FF },
        { 0x1E00, 0x1EFF }, { 0x2000, 0x200A }, { 0x2010, 0x2027 },
        { 0x202F, 0x205F }, { 0x2070, 0x2071 }, { 0x2074, 0x208E },
        { 0x2090, 0x209C }, { 0x20A0, 0x20BF }, { 0x2100, 0x2131 },
        { 0x2133, 0x214D }, { 0x2150, 0x2182 }, { 0x2190, 0x2319 },
        { 0x2500, 0x25FC }, { 0x2600, 0x2613 }, { 0x2660, 0x2667 },
        { 0x2669, 0x266F }, { 0x2713, 0x2718 },
    };
    for (uint32_t i = 0; i < sizeof(ranges) / sizeof(ranges[0]); i++)
        if (c <= ranges[i][1])
            return c >= ranges[i][0];
    return 0;
}

/*
 * What to add to a capital letter to get the small one. If that is 1, the
 * two take turns, and first and last are capital ones.
 */
static const struct letters {
    uint16_t first, last;
    int16_t add;
} letters[] = {
    { 0x0041, 0x005A, 32 },
    { 0x00C0, 0x00D6, 32 }, { 0x00D8, 0x00DE, 32 }, { 0x0100, 0x012E, 1 },
    { 0x0132, 0x0136, 1 }, { 0x0139, 0x0147, 1 }, { 0x014A, 0x0176, 1 },
    { 0x0178, 0x0178, -121 }, { 0x0179, 0x017D, 1 }, { 0x0181, 0x0181, 210 },
    { 0x0182, 0x0184, 1 }, { 0x0186, 0x0186, 206 }, { 0x0187, 0x0187, 1 },
    { 0x0189, 0x018A, 205 }, { 0x018B, 0x018B, 1 }, { 0x018E, 0x018E, 79 },
    { 0x018F, 0x018F, 202 }, { 0x0190, 0x0190, 203 }, { 0x0191, 0x0191, 1 },
    { 0x0193, 0x0193, 205 }, { 0x0194, 0x0194, 207 }, { 0x0196, 0x0196, 211 },
    { 0x0197, 0x0197, 209 }, { 0x0198, 0x0198, 1 }, { 0x019C, 0x019C, 211 },
    { 0x019D, 0x019D, 213 }, { 0x019F, 0x019F, 214 }, { 0x01A0, 0x01A4, 1 },
    { 0x01A6, 0x01A6, 218 }, { 0x01A7, 0x01A7, 1 }, { 0x01A9, 0x01A9, 218 },
    { 0x01AC, 0x01AC, 1 }, { 0x01AE, 0x01AE, 218 }, { 0x01AF, 0x01AF, 1 },
    { 0x01B1, 0x01B2, 217 }, { 0x01B3, 0x01B5, 1 }, { 0x01B7, 0x01B7, 219 },
    { 0x01B8, 0x01B8, 1 }, { 0x01BC, 0x01BC, 1 }, { 0x01C4, 0x01C4, 2 },
    { 0x01C7, 0x01C7, 2 }, { 0x01CA, 0x01CA, 2 }, { 0x01CD, 0x01DB, 1 },
    { 0x01DE, 0x01EE, 1 }, { 0x01F1, 0x01F1, 2 }, { 0x01F4, 0x01F4, 1 },
    { 0x01F6, 0x01F6, -97 }, { 0x01F7, 0x01F7, -56 }, { 0x01F8, 0x021E, 1 },
    { 0x0220, 0x0220, -130 }, { 0x0222, 0x0232, 1 }, { 0x023B, 0x023B, 1 },
    { 0x023D, 0x023D, -163 }, { 0x0241, 0x0241, 1 }, { 0x0243, 0x0243, -195 },
    { 0x0244, 0x0244, 69 }, { 0x0245, 0x0245, 71 }, { 0x0246, 0x024E, 1 },
    /* Greek. The sigma at the end of a word comes last, so that it isn't
     * found on the way back. */
    { 0x0370, 0x0372, 1 }, { 0x0376, 0x0376, 1 }, { 0x037F, 0x037F, 116 },
    { 0x0386, 0x0386, 38 }, { 0x0388, 0x038A, 37 }, { 0x038C, 0x038C, 64 },
    { 0x038E, 0x038F, 63 }, { 0x0391, 0x03A1, 32 }, { 0x03A3, 0x03AB, 32 },
    { 0x03CF, 0x03CF, 8 }, { 0x03D8, 0x03EE, 1 }, { 0x03F7, 0x03F7, 1 },
    { 0x03F9, 0x03F9, -7 }, { 0x03FA, 0x03FA, 1 }, { 0x03FD, 0x03FF, -130 },
    { 0x03C2, 0x03C2, 1 },
    /* Cyrillic, Armenian, Latin again, and the Roman numbers. */
    { 0x0400, 0x040F, 80 }, { 0x0410, 0x042F, 32 }, { 0x0460, 0x0480, 1 },
    { 0x048A, 0x04BE, 1 }, { 0x04C0, 0x04C0, 15 }, { 0x04C1, 0x04CD, 1 },
    { 0x04D0, 0x052E, 1 }, { 0x0531, 0x0556, 48 }, { 0x1E00, 0x1E94, 1 },
    { 0x1EA0, 0x1EFE, 1 }, { 0x2160, 0x216F, 16 },
};

/* Is c one of the capital letters there? */
static int is_in(const struct letters *l, uint32_t c)
{
    return c >= l->first && c <= l->last &&
           (l->add != 1 || !((c - l->first) & 1));
}

uint32_t utf8_small(uint32_t c)
{
    if (c < 0x80)               /* most are, and it has to be quick */
        return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
    for (uint32_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++)
        if (is_in(&letters[i], c))
            return c + (uint32_t)letters[i].add;
    return c;
}

uint32_t utf8_capital(uint32_t c)
{
    for (uint32_t i = 0; i < sizeof(letters) / sizeof(letters[0]); i++)
        if (is_in(&letters[i], c - (uint32_t)letters[i].add))
            return c - (uint32_t)letters[i].add;
    return c;
}
