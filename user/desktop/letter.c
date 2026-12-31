#include "page.h"

/* The letters in the source of a page: their codes and their names. */

/* Between 0x80 and 0x9F, where Unicode has none. */
static const unsigned short windows_letters[32] = {
    0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
    0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178,
};

/* The names of the letters from 160 on, */
static const char latin_names[] =
    "nbsp iexcl cent pound curren yen brvbar sect uml copy ordf laquo not shy "
    "reg macr deg plusmn sup2 sup3 acute micro para middot cedil sup1 ordm "
    "raquo frac14 frac12 frac34 iquest Agrave Aacute Acirc Atilde Auml Aring "
    "AElig Ccedil Egrave Eacute Ecirc Euml Igrave Iacute Icirc Iuml ETH "
    "Ntilde Ograve Oacute Ocirc Otilde Ouml times Oslash Ugrave Uacute Ucirc "
    "Uuml Yacute THORN szlig agrave aacute acirc atilde auml aring aelig "
    "ccedil egrave eacute ecirc euml igrave iacute icirc iuml eth ntilde "
    "ograve oacute ocirc otilde ouml divide oslash ugrave uacute ucirc uuml "
    "yacute thorn yuml ";
/* and others that are used. */
static const struct {
    char name[8];
    unsigned short c;
} other_names[] = {
    { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' },
    { "apos", '\'' }, { "AMP", '&' }, { "LT", '<' }, { "GT", '>' },
    { "QUOT", '"' }, { "COPY", 0xA9 }, { "REG", 0xAE },
    { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 },
    { "rsquo", 0x2019 }, { "sbquo", 0x201A }, { "ldquo", 0x201C },
    { "rdquo", 0x201D }, { "bdquo", 0x201E }, { "hellip", 0x2026 },
    { "bull", 0x2022 }, { "dagger", 0x2020 }, { "Dagger", 0x2021 },
    { "lsaquo", 0x2039 }, { "rsaquo", 0x203A }, { "permil", 0x2030 },
    { "prime", 0x2032 }, { "Prime", 0x2033 }, { "euro", 0x20AC },
    { "trade", 0x2122 }, { "larr", 0x2190 }, { "uarr", 0x2191 },
    { "rarr", 0x2192 }, { "darr", 0x2193 }, { "harr", 0x2194 },
    { "minus", 0x2212 }, { "le", 0x2264 }, { "ge", 0x2265 },
    { "ne", 0x2260 }, { "asymp", 0x2248 }, { "infin", 0x221E },
    { "radic", 0x221A }, { "check", 0x2713 }, { "hearts", 0x2665 },
    { "spades", 0x2660 }, { "clubs", 0x2663 }, { "diams", 0x2666 },
    { "OElig", 0x152 }, { "oelig", 0x153 }, { "Scaron", 0x160 },
    { "scaron", 0x161 }, { "Yuml", 0x178 }, { "fnof", 0x192 },
    { "circ", 0x2C6 }, { "tilde", 0x2DC }, { "ensp", ' ' }, { "emsp", ' ' },
    { "thinsp", ' ' }, { "zwnj", 0x200C }, { "zwj", 0x200D },
    { "lrm", 0x200E }, { "rlm", 0x200F }, { "nbsp", 0xA0 },
};

static unsigned named_letter(const char *name, int n)
{
    unsigned c = 160;
    for (const char *s = latin_names; *s; s++, c++) {
        int i = 0;
        while (i < n && s[i] == name[i])
            i++;
        if (i == n && s[i] == ' ')
            return c;
        while (*s != ' ')
            s++;
    }
    for (unsigned i = 0; i < sizeof(other_names) / sizeof(other_names[0]); i++)
        if ((int)strlen(other_names[i].name) == n &&
            memcmp(name, other_names[i].name, (size_t)n) == 0)
            return other_names[i].c;
    return 0;
}

static unsigned letter_numbered(unsigned c)
{
    if (c >= 0x80 && c < 0xA0)
        c = windows_letters[c - 0x80];
    return c == 0 || c > 0x10FFFF || (c >= 0xD800 && c < 0xE000) ? 0xFFFD : c;
}

/* What begins with & there. Returns how long it is, or 0 if that is only an
 * &, as in "bread & butter", or a name that nobody knows. */
static int entity(const char *s, int n, unsigned *c)
{
    int i = 1;
    n = min(n, ENTITY);
    if (n > 2 && s[1] == '#') {
        int hex = lower(s[2]) == 'x', start = i = 2 + hex;
        unsigned v = 0;
        for (; i < n; i++) {
            int digit = is_digit(s[i]) ? s[i] - '0' :
                        hex && lower(s[i]) >= 'a' && lower(s[i]) <= 'f'
                        ? lower(s[i]) - 'a' + 10 : -1;
            if (digit < 0)
                break;
            v = v > 0x10FFFF ? v : v * (hex ? 16 : 10) + (unsigned)digit;
        }
        if (i == start)
            return 0;
        *c = letter_numbered(v);
        return i < n && s[i] == ';' ? i + 1 : i;
    }
    while (i < n && (is_letter(s[i]) || is_digit(s[i])))
        i++;
    if (i == 1 || !(*c = named_letter(s + 1, i - 1)))
        return 0;
    if (i < n && s[i] == ';')
        return i + 1;
    return i < n && s[i] == '=' ? 0 : i;        /* "?a=1&copy=2" */
}

/* The next letter in the source, or in an attribute. Returns how many bytes it
 * takes. What isn't UTF-8 is taken for windows-1252, which nearly always is
 * what the author had. */
int next_letter(const char *s, int n, int windows, unsigned *c)
{
    uint32_t u;
    int length = windows ? 0 : utf8_get(s, (unsigned)n, &u);
    if (*s == '&' && (length = entity(s, n, c)))
        return length;
    if (length) {
        *c = u;
        return length;
    }
    *c = (unsigned char)*s;
    if (*c >= 0x80 && *c < 0xA0)
        *c = windows_letters[*c - 0x80];
    return 1;
}

/* What the fonts can show of it: 0 for nothing. All spaces that may be broken
 * are the same, but for tabs and line ends. */
unsigned plain_letter(unsigned c)
{
    if (c < 0x7F)
        return c >= ' ' || is_blank((int)c) ? c : 0;
    if (c < 0xA0 || c == 0xAD)
        return 0;
    if (c < 0x300)
        return c;
    if (c < 0x370)                      /* accents for the letter before */
        return 0;
    if (c >= 0x2000 && c < 0x2070) {
        if (c <= 0x200A || c == 0x2028 || c == 0x2029 || c == 0x205F)
            return ' ';
        if (c < 0x2010 || (c >= 0x202A && c <= 0x202E) || c >= 0x2060)
            return 0;
        return c <= 0x2011 ? '-' : c == 0x2015 ? 0x2014 :
               c == 0x202F ? 0xA0 : c == 0x2032 ? '\'' :
               c == 0x2033 ? '"' : c;
    }
    if (c == 0x3000)
        return ' ';
    if (c == 0xFEFF || (c >= 0xFE00 && c < 0xFE10))
        return 0;
    return c < 0x10000 ? c : 0xFFFD;
}
