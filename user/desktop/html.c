#include "page.h"

/*
 * Reading a page: from its source to its contents, see page.h. The source is
 * taken as it is found on the web, where end tags are missing, or come in the
 * wrong order, or belong to nothing.
 *
 * What a tag asks for, such as a new paragraph, isn't written before there is
 * a letter for it: see begin. So empty paragraphs, spaces at the end of a line
 * and cells with nothing in them leave no trace.
 */

const unsigned char code_length[CODES] = {
    [C_STYLE] = 1, [C_LINK] = 3, [C_BLOCK] = 5, [C_MARK] = 1, [C_SPACE] = 1,
    [C_OBJECT] = 2, [C_TABLE] = 3, [C_CELL] = 4, [C_END_TABLE] = 2,
};

/* A page of 1 MB can ask for much more than that. */
#define CONTENTS_MOST (2 * 1024 * 1024)
#define BLOCKS_MOST   100000
#define TABLES_MOST   8000
#define OBJECTS_MOST  60000
#define CONTROLS_MOST 500
#define PLACES_MOST   50000

#define STEP       4096         /* so many bytes of the source at a time */
#define TAG_MOST   16384        /* nothing is looked for further on in a tag */
#define ENTITY     16           /* and "&thetasym;" is one of the longest */

#define PARAGRAPH_GAP 7         /* dots */
#define TABLE_GAP     6
#define ROW_GAP       2
#define INDENT        20
#define MARK_GAP      6
#define LONG          200       /* a cell so wide gets lines of its own */

/* ---- elements ------------------------------------------------------------ */

enum kind {
    STYLED,                     /* value: a style */
    LINKED, FONT, QUOTED,
    PARAGRAPH, BLOCK,           /* value: the gap around it */
    DIVISION, HEADING, LINE_BREAK, RULE,
    LIST,                       /* value: 1 with numbers */
    ITEM, TERMS, TERM, MEANING, QUOTE, WRITTEN,
    TABLE, ROW, CELL, CAPTION,
    PICTURE, FRAME, META, BASE, FORM, INPUT,
    /* What is in one of these isn't HTML. */
    SKIPPED, TITLE, AREA, PRESSED, SELECT
};

static const struct tag {
    char name[11];
    unsigned char kind, value;
} tags[] = {
    { "a", LINKED, 0 }, { "p", PARAGRAPH, 0 }, { "br", LINE_BREAK, 0 },
    { "b", STYLED, THICK }, { "strong", STYLED, THICK },
    { "code", STYLED, CODE }, { "tt", STYLED, CODE }, { "kbd", STYLED, CODE },
    { "samp", STYLED, CODE }, { "sup", STYLED, RAISED },
    { "sub", STYLED, LOWERED }, { "s", STYLED, STRUCK },
    { "strike", STYLED, STRUCK }, { "del", STYLED, STRUCK },
    { "font", FONT, 0 }, { "q", QUOTED, 0 },
    { "div", DIVISION, 0 }, { "center", DIVISION, 1 },
    { "h1", HEADING, 1 }, { "h2", HEADING, 2 }, { "h3", HEADING, 3 },
    { "h4", HEADING, 4 }, { "h5", HEADING, 5 }, { "h6", HEADING, 6 },
    { "ul", LIST, 0 }, { "ol", LIST, 1 }, { "menu", LIST, 0 },
    { "dir", LIST, 0 }, { "li", ITEM, 0 },
    { "dl", TERMS, 0 }, { "dt", TERM, 0 }, { "dd", MEANING, 0 },
    { "blockquote", QUOTE, 0 }, { "hr", RULE, 0 },
    { "pre", WRITTEN, 0 }, { "listing", WRITTEN, 0 }, { "xmp", WRITTEN, 0 },
    { "plaintext", WRITTEN, 0 },
    { "table", TABLE, 0 }, { "tr", ROW, 0 }, { "td", CELL, 0 },
    { "th", CELL, THICK }, { "caption", CAPTION, 0 },
    { "img", PICTURE, 0 }, { "frame", FRAME, 0 }, { "iframe", FRAME, 0 },
    { "meta", META, 0 }, { "base", BASE, 0 },
    { "form", FORM, 0 }, { "input", INPUT, 0 },
    { "script", SKIPPED, 0 }, { "style", SKIPPED, 0 }, { "svg", SKIPPED, 0 },
    { "template", SKIPPED, 0 }, { "datalist", SKIPPED, 0 },
    { "dialog", SKIPPED, 0 }, { "title", TITLE, 0 }, { "textarea", AREA, 0 },
    { "button", PRESSED, 0 }, { "select", SELECT, 0 },
    { "body", BLOCK, 0 }, { "section", BLOCK, 0 }, { "article", BLOCK, 0 },
    { "main", BLOCK, 0 }, { "header", BLOCK, 0 }, { "footer", BLOCK, 0 },
    { "nav", BLOCK, 0 }, { "aside", BLOCK, 0 }, { "address", BLOCK, 0 },
    { "details", BLOCK, 0 }, { "summary", BLOCK, 0 },
    { "fieldset", BLOCK, PARAGRAPH_GAP }, { "legend", BLOCK, 0 },
    { "figure", BLOCK, PARAGRAPH_GAP }, { "figcaption", BLOCK, 0 },
    { "hgroup", BLOCK, 0 }, { "search", BLOCK, 0 },
};
#define TAGS (int)(sizeof(tags) / sizeof(tags[0]))

/* The gaps above and below a heading. */
static const unsigned char heading_gaps[7][2] = {
    { 0, 0 }, { 14, 8 }, { 16, 6 }, { 14, 4 }, { 12, 3 }, { 12, 3 }, { 12, 3 }
};

static int is_blank(int c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static int is_letter(int c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int is_digit(int c)
{
    return c >= '0' && c <= '9';
}

/* The element whose name begins there, or -1; and what is behind the name. */
static int tag_at(const char *s, const char *end, const char **behind)
{
    char name[sizeof(tags[0].name)];
    unsigned n = 0;
    for (; s < end && (is_letter(*s) || is_digit(*s)); s++)
        if (n < sizeof(name))
            name[n++] = lower(*s);
    *behind = s;
    if (n == sizeof(name))
        return -1;
    name[n] = '\0';
    for (int i = 0; i < TAGS; i++)
        if (name[0] == tags[i].name[0] && strcmp(name, tags[i].name) == 0)
            return i;
    return -1;
}

/* ---- memory -------------------------------------------------------------- */

/* Room for so many things, of `size` bytes each. */
static void *room_for(struct page *p, void *things, int *room, int count,
                      int size)
{
    int wanted = max(count, *room + *room / 2 + 16);
    if (count <= *room || p->failed)
        return things;
    void *new = realloc(things, (size_t)wanted * (size_t)size);
    if (!new)
        new = realloc(things, (size_t)(wanted = count) * (size_t)size);
    if (!new) {
        p->failed = 1;
        return things;
    }
    *room = wanted;
    return new;
}

/* A new one in a list, or -1. */
int add_one(struct page *p, void **things, struct list *l, int size, int most)
{
    if (l->count >= most)
        return -1;
    *things = room_for(p, *things, &l->room, l->count + 1, size);
    if (p->failed)
        return -1;
    memset((char *)*things + l->count * size, 0, (size_t)size);
    return l->count++;
}

/* Keep a text. Returns its place in strings, where "" is at 0. */
static int keep(struct page *p, const char *text)
{
    int n = (int)strlen(text) + 1, at = p->strings_size;
    if (n == 1 && at)
        return 0;
    p->strings = room_for(p, p->strings, &p->strings_room, at + n, 1);
    if (p->failed)
        return 0;
    memcpy(p->strings + at, text, (size_t)n);
    p->strings_size += n;
    return at;
}

/* ---- letters ------------------------------------------------------------- */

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
static int next_letter(const struct page *p, const char *s, int n, unsigned *c)
{
    uint32_t u;
    int length = p->windows ? 0 : utf8_get(s, (unsigned)n, &u);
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
static unsigned plain_letter(unsigned c)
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

/* ---- attributes ---------------------------------------------------------- */

/* The text between two places of the source, without spaces around it and only
 * one between words. `tagged`: there may be tags in it, which don't count. */
static void text_of(const struct page *p, const char *s, const char *end,
                    int tagged, char *to, int size)
{
    int n = 0, space = 0;
    while (s < end && n < size - 5) {
        unsigned c;
        if (tagged && *s == '<') {
            while (s < end && *s != '>')
                s++;
            s += s < end;
            continue;
        }
        s += next_letter(p, s, (int)(end - s), &c);
        c = plain_letter(c);
        if (is_blank((int)c)) {
            space = n > 0;
        } else if (c) {
            if (space)
                to[n++] = ' ';
            n += utf8_put(c, to + n);
            space = 0;
        }
    }
    to[n] = '\0';
}

/* The attributes of a tag. */
struct attributes {
    const char *from, *to;
};

/* The value of one, which is "" if it has none. 0 if it isn't there. */
static int attribute(const struct page *p, const struct attributes *a,
                     const char *name, char *value, int size)
{
    const char *s = a->from, *end = a->to;
    value[0] = '\0';
    while (s < end) {
        const char *from = s, *to;
        int n = 0, same = 1;
        while (s < end && !is_blank(*s) && *s != '/' &&
               (*s != '=' || s == from)) {
            same = same && name[n] && lower(*s) == name[n];
            n += same;
            s++;
        }
        same = same && s > from && !name[n];
        const char *behind = s;
        while (s < end && is_blank(*s))
            s++;
        if (s < end && *s == '=' && behind > from) {
            for (s++; s < end && is_blank(*s); )
                s++;
            char quote = s < end && (*s == '"' || *s == '\'') ? *s++ : 0;
            for (from = s; s < end; s++)
                if (quote ? *s == quote : is_blank(*s))
                    break;
            to = s;
            s += quote && s < end;
            if (same)
                text_of(p, from, to, 0, value, size);
        } else if (s == behind && s < end) {
            s++;                                /* a / */
        }
        if (same)
            return 1;
    }
    return 0;
}

static int is_word(const char *text, const char *word)
{
    while (*word && lower(*text) == *word) {
        text++;
        word++;
    }
    return !*word && !*text;
}

static int is_attribute(const struct page *p, const struct attributes *a,
                        const char *name, const char *value)
{
    char text[32];
    return attribute(p, a, name, text, sizeof(text)) && is_word(text, value);
}

/* A small number. */
static int number_of(const struct page *p, const struct attributes *a,
                     const char *name, int otherwise)
{
    char text[16];
    const char *s = text;
    int v = 0;
    if (!attribute(p, a, name, text, sizeof(text)) || !is_digit(*s))
        return otherwise;
    for (; is_digit(*s) && v < 100000; s++)
        v = 10 * v + *s - '0';
    return v;
}

enum { NO_ALIGN, CENTRED, NOT_CENTRED };
static int align_of(const struct page *p, const struct attributes *a)
{
    char text[16];
    if (!attribute(p, a, "align", text, sizeof(text)))
        return NO_ALIGN;
    return is_word(text, "center") || is_word(text, "middle") ? CENTRED
                                                              : NOT_CENTRED;
}

/* ---- writing the contents ------------------------------------------------ */

/* Is there room for so many bytes more? */
static int more(struct page *p, int n)
{
    if (p->length + n > CONTENTS_MOST)
        p->full = 1;
    p->contents = room_for(p, p->contents, &p->contents_room, p->length + n,
                           1);
    return !p->failed;
}

static void put_code(struct page *p, enum code code, const int data[])
{
    int n = code_length[code];
    if (!more(p, 1 + n))
        return;
    unsigned char *to = p->contents + p->length;
    *to++ = (unsigned char)code;
    for (int i = 0; i < n; i++)
        *to++ = (unsigned char)data[i];
    p->length += 1 + n;
}
#define PUT(p, code, ...) put_code(p, code, (const int[]){ __VA_ARGS__ })

static void put_letter(struct page *p, unsigned c)
{
    if (!more(p, 4))
        return;
    p->length += utf8_put(c, (char *)p->contents + p->length);
    p->width_now += letter_width(p->now_style, c);
}

static void set_style(struct page *p, int style, int link)
{
    if (link != p->now_link)
        PUT(p, C_LINK, link, link >> 8, link >> 16);
    if (style != p->now_style)
        PUT(p, C_STYLE, style);
    p->now_link = link;
    p->now_style = style;
}

static struct table *table_now(struct page *p)
{
    return p->table < 0 ? 0 : &p->tables[p->table];
}

static int align_now(const struct page *p)
{
    int align = p->line_align ? p->line_align : p->align;
    return align == CENTRED;
}

/* What was asked for before has been done. */
static void nothing_waits(struct page *p)
{
    p->block = p->gap = p->breaks = p->space = 0;
}

static void put_block(struct page *p, int lines, int gap, int left, int align)
{
    PUT(p, C_BLOCK, lines, gap, left, p->right, align);
    p->blocks += lines;
    p->now_left = left;
    p->now_right = p->right;
    p->now_align = align;
    p->width_now = 0;
    nothing_waits(p);
}

/* There is something in this cell. */
static void begin_cell(struct page *p, struct table *t)
{
    int align = align_now(p), gap = p->gap;
    if (t->new_row || t->column == NO_COLUMN)
        put_block(p, 1, max(gap, ROW_GAP), 0, 0);
    PUT(p, C_CELL, p->table, p->table >> 8, t->column, 0);
    t->cell = p->failed ? -1 : p->length - 1;
    t->begun = 1;
    if (t->column != NO_COLUMN) {
        t->columns = (unsigned char)max(t->columns, t->column + 1);
        t->new_row = 0;
    }
    p->now_left = p->now_align = 0;
    if (p->left || align || gap)        /* the gap only counts if it isn't in a
                                         * line with others */
        put_block(p, 1, gap, p->left, align);
    p->width_now = p->left;
    nothing_waits(p);
}

/* A letter or a thing is next. First comes all that was asked for. */
static void begin(struct page *p)
{
    struct table *t = table_now(p);
    if (t && !t->begun) {
        begin_cell(p, t);
    } else if (p->block || p->breaks) {
        /* The one at the end of a block doesn't show. More of them make space,
         * but not a whole window of it. */
        int most = p->style & EXACT ? 20 : 2, align = align_now(p);
        int blank = limit(p->breaks - 1, 0, most);
        if (t)
            t->is_tall = 1;
        if (!p->block && !blank && p->left == p->now_left &&
            p->right == p->now_right && align == p->now_align) {
            PUT(p, C_BREAK, 0);
            p->blocks++;
            p->width_now = 0;
            nothing_waits(p);
        } else {
            put_block(p, 1 + blank, p->gap, p->left, align);
        }
    }
    if (p->blocks > BLOCKS_MOST)
        p->full = 1;

    if (p->mark[0]) {
        const char *s = p->mark;
        uint32_t c;
        set_style(p, 0, 0);
        PUT(p, C_MARK, text_width(SMALL, s) + MARK_GAP);
        while (*s) {
            s += utf8_get(s, 4, &c);
            put_letter(p, c);
        }
        PUT(p, C_SPACE, MARK_GAP);
        p->width_now = p->now_left;     /* it is outside of the block */
        p->mark[0] = '\0';
    }
    if (p->space) {
        /* A link isn't underlined further than its words. */
        if (p->link != p->now_link || p->now_style & STRUCK)
            set_style(p, p->now_style & p->style, 0);
        put_letter(p, ' ');
        p->space = 0;
    }
    set_style(p, p->style, p->link);
}

/* A letter of the text of the page. */
static void add_letter(struct page *p, unsigned c)
{
    const struct table *t = table_now(p);
    int after = p->after_return;
    c = plain_letter(c);
    if (!c)
        return;
    if (!(p->style & EXACT)) {
        if (is_blank((int)c)) {
            p->space = 1;
            return;
        }
    } else if (c == '\n' || c == '\r') {
        p->after_return = c == '\r';
        if (after == 2 || (after == 1 && c == '\n'))
            return;                     /* it belongs to what was before it */
        p->breaks++;
        p->column = 0;
        return;
    } else if (c == '\t') {
        begin(p);
        do
            put_letter(p, ' ');
        while (++p->column % 8);
        p->after_return = 0;
        return;
    }
    p->after_return = 0;
    p->column++;
    if (p->block || p->breaks || p->space || p->mark[0] ||
        p->style != p->now_style || p->link != p->now_link || (t && !t->begun))
        begin(p);
    put_letter(p, c == '\f' ? ' ' : c);
}

/* The same for text that isn't in the source. */
static void add_text(struct page *p, const char *s)
{
    uint32_t c;
    int n;
    for (; (n = utf8_get(s, 4, &c)) && c; s += n)
        add_letter(p, c);
}

static void new_block(struct page *p, int gap)
{
    p->gap = max(p->gap, gap);
    p->block = 1;
    p->space = p->line_align = 0;
}

static void add_object(struct page *p, int control, const char *text, int wide)
{
    void *objects = p->objects;
    int i = add_one(p, &objects, &p->object_list, sizeof(*p->objects),
                    OBJECTS_MOST);
    p->objects = objects;
    if (i < 0)
        return;
    begin(p);
    p->objects[i].control = control;
    p->objects[i].text = keep(p, text);
    p->objects[i].wide = (short)limit(wide, 0, 340);
    PUT(p, C_OBJECT, i, i >> 8);
    p->width_now += object_width(p, &p->objects[i]);
}

/* ---- open elements ------------------------------------------------------- */

static enum kind kind_of(const struct page *p, int i)
{
    return tags[p->open[i].tag].kind;
}

/* What the open ones say together. */
static void look_at_open(struct page *p)
{
    p->style = p->plain ? CODE | EXACT : 0;
    p->link = p->left = p->right = 0;
    p->align = NO_ALIGN;
    p->table = -1;
    for (int i = 0; i < p->depth; i++) {
        const struct open *o = &p->open[i];
        p->style |= o->style;
        p->left += o->left;
        p->right += o->right;
        if (o->align)
            p->align = o->align;
        if (kind_of(p, i) == LINKED) {
            p->link = o->number;
        } else if (kind_of(p, i) == TABLE) {
            p->table = o->number;
            p->left = 0;                /* it is where the table is */
            p->align = NO_ALIGN;
        }
    }
    p->left = min(p->left, 200);
    p->right = min(p->right, 100);
}

/* Null if there are too many. */
static struct open *enter(struct page *p, int tag)
{
    if (p->depth == DEEPEST)
        return 0;
    struct open *o = &p->open[p->depth++];
    memset(o, 0, sizeof(*o));
    o->tag = (unsigned char)tag;
    o->start = p->length;
    return o;
}

static void end_cell(struct page *p)
{
    struct table *t = table_now(p);
    if (t->begun) {
        int tall = t->is_tall || t->column == NO_COLUMN;
        int wide = min(p->width_now, 30000);
        if (t->is_tall && t->column != NO_COLUMN)
            t->tall = (unsigned char)min(t->tall, t->column);
        else if (t->column < COLUMNS && t->span == 1)
            t->wide[t->column] = (short)max(t->wide[t->column], wide);
        if (t->cell >= 0 && (tall || wide > LONG))
            p->contents[t->cell] = TALL;
        nothing_waits(p);
    }
    t->column = NO_COLUMN;
    t->begun = t->is_tall = 0;
}

/* The element at this place ends. */
static void leave(struct page *p, int i)
{
    enum kind kind = kind_of(p, i);
    if (kind == LINKED && p->bare && p->open[i].start == p->length)
        add_object(p, -1, "picture", text_width(SMALL, "picture") + 8);
    if (kind == CELL)
        end_cell(p);
    if (kind == TABLE) {
        end_cell(p);
        PUT(p, C_END_TABLE, p->table, p->table >> 8);
    }
    p->depth--;
    memmove(&p->open[i], &p->open[i + 1],
            (size_t)(p->depth - i) * sizeof(p->open[0]));
    look_at_open(p);
}

/* All but the first ones. */
static void leave_to(struct page *p, int depth)
{
    while (p->depth > depth)
        leave(p, p->depth - 1);
}

/* The last one that is open, of this kind and with this tag, unless tag is -1.
 * -1 if there is none. Nothing in a cell ends what is outside of it. */
static int nearest(const struct page *p, enum kind kind, int tag)
{
    for (int i = p->depth - 1; i >= 0; i--) {
        enum kind k = kind_of(p, i);
        if (k == kind && (tag < 0 || p->open[i].tag == tag))
            return i;
        if (k == TABLE || (k == CELL && kind != TABLE))
            return -1;
    }
    return -1;
}

static void end_heading(struct page *p, int i)
{
    int gap = heading_gaps[tags[p->open[i].tag].value][1];
    leave_to(p, i);
    new_block(p, gap);
}

/* A tag that begins a new block. If a heading has no end, it ends here. */
static void block_tag(struct page *p, int gap)
{
    int i = nearest(p, HEADING, -1);
    if (i >= 0 && p->open[i].start < p->length)
        end_heading(p, i);
    new_block(p, gap);
}

/* ---- links and names ------------------------------------------------------ */

/* The number of a new one, + 1, or 0. */
static int new_link(struct page *p, const char *address)
{
    void *links = p->links;
    int i = add_one(p, &links, &p->link_list, sizeof(*p->links), 0xFFFFFF);
    p->links = links;
    if (i >= 0)
        p->links[i] = keep(p, address);
    return i + 1;
}

static void add_name(struct page *p, const char *name)
{
    void *places = p->places;
    int i = *name ? add_one(p, &places, &p->place_list, sizeof(*p->places),
                            PLACES_MOST) : -1;
    p->places = places;
    if (i >= 0) {
        p->places[i].at = p->length;
        p->places[i].name = keep(p, name);
    }
}

/* A link in a block of its own. */
static void add_link(struct page *p, const char *before, const char *text,
                     const char *address)
{
    int style = p->style, link = p->link;
    new_block(p, PARAGRAPH_GAP);
    add_text(p, before);
    p->style = 0;
    p->link = new_link(p, address);
    add_text(p, text);
    p->style = style;
    p->link = link;
    new_block(p, PARAGRAPH_GAP);
}

/* ---- tables --------------------------------------------------------------- */

static void begin_table(struct page *p, int tag)
{
    void *tables = p->tables;
    int i = p->depth < DEEPEST ? add_one(p, &tables, &p->table_list,
                                         sizeof(*p->tables), TABLES_MOST) : -1;
    p->tables = tables;
    block_tag(p, TABLE_GAP);
    if (i < 0)
        return;
    struct table *t = table_now(p);
    if (t) {                            /* one in another */
        if (!t->begun)
            begin_cell(p, t);
        t->is_tall = 1;
    }
    PUT(p, C_TABLE, i, i >> 8, p->left);
    enter(p, tag)->number = i;
    look_at_open(p);
    t = table_now(p);
    t->tall = t->column = NO_COLUMN;
    t->new_row = 1;
}

/* What comes next is in the table itself. 0 if there is none. */
static int in_table(struct page *p)
{
    int i = nearest(p, TABLE, -1);
    if (i < 0)
        return 0;
    leave_to(p, i + 1);
    end_cell(p);
    return 1;
}

static void begin_cell_tag(struct page *p, int tag, const struct attributes *a)
{
    if (!in_table(p)) {
        new_block(p, 0);
        return;
    }
    struct table *t = table_now(p);
    int span = limit(number_of(p, a, "colspan", 1), 1, 100);
    t->column = (unsigned char)min(t->next, NO_COLUMN - 1);
    t->span = (unsigned char)span;
    t->next = (unsigned char)min(t->next + span, NO_COLUMN - 1);
    struct open *o = enter(p, tag);
    if (o) {
        o->style = tags[tag].value;
        o->align = (unsigned char)align_of(p, a);
        look_at_open(p);
    }
    p->space = 0;
}

/* ---- forms ---------------------------------------------------------------- */

static void begin_form(struct page *p, const struct attributes *a, char *value)
{
    void *forms = p->forms;
    int i = add_one(p, &forms, &p->form_list, sizeof(*p->forms),
                    CONTROLS_MOST);
    p->forms = forms;
    p->form = i;
    new_block(p, 0);
    if (i < 0)
        return;
    attribute(p, a, "action", value, LINK_SIZE);
    p->forms[i].action = keep(p, value);
    p->forms[i].post = is_attribute(p, a, "method", "post");
}

/* A new one with this value, or -1. */
static int new_control(struct page *p, int kind, const struct attributes *a,
                       const char *value)
{
    char name[128];
    void *controls = p->controls;
    int i = add_one(p, &controls, &p->control_list, sizeof(*p->controls),
                    CONTROLS_MOST);
    p->controls = controls;
    if (i < 0)
        return -1;
    attribute(p, a, "name", name, sizeof(name));
    struct control *c = &p->controls[i];
    c->kind = kind;
    c->form = p->form;
    c->name = keep(p, name);
    if (!html_type(p, i, value))
        p->failed = 1;
    return i;
}

static void add_button(struct page *p, const struct attributes *a,
                       const char *value, const char *label)
{
    int i = new_control(p, BUTTON, a, value);
    if (!*label)
        label = "Submit";
    if (i >= 0)
        add_object(p, i, label, text_width(SYSTEM, label) + 20);
}

static void add_input(struct page *p, const struct attributes *a, char *value)
{
    /* What isn't here is a field, such as "search" and "email". */
    static const struct {
        char type[9];
        signed char kind;       /* -1: it is good for nothing here */
    } types[] = {
        { "hidden", HIDDEN }, { "submit", BUTTON }, { "image", BUTTON },
        { "checkbox", BOX }, { "radio", CHOICE }, { "button", -1 },
        { "reset", -1 }, { "file", -1 },
    };
    char type[16];
    int kind = FIELD, i;
    attribute(p, a, "type", type, sizeof(type));
    for (unsigned k = 0; k < sizeof(types) / sizeof(types[0]); k++)
        if (is_word(type, types[k].type))
            kind = types[k].kind;
    if (kind < 0)
        return;
    int has_value = attribute(p, a, "value", value, LINK_SIZE);
    if (kind == BUTTON) {
        if (!has_value)
            attribute(p, a, "alt", value, LINK_SIZE);
        add_button(p, a, value, value);
        return;
    }
    i = new_control(p, kind, a, kind >= BOX && kind != HIDDEN && !has_value
                                ? "on" : value);
    if (i < 0 || kind == HIDDEN)
        return;
    char no[2];
    p->controls[i].on = kind != FIELD &&
                        attribute(p, a, "checked", no, sizeof(no));
    int letters = limit(number_of(p, a, "size", 20), 3, 38);
    add_object(p, i, "", kind == FIELD ? 6 * letters + 10 : 11);
}

/* Of its choices only the first one, or the one that is chosen already, is
 * sent. */
static void read_select(struct page *p, const struct attributes *a,
                        const char *s, const char *end, char *value)
{
    const char *behind;
    char no[2];
    int found = 0, chosen = 0;
    if (end - s > TAG_MOST)
        end = s + TAG_MOST;
    value[0] = '\0';
    for (; s < end && !chosen; s++) {
        if (*s != '<')
            continue;
        const char *name = s + 1;
        for (behind = name; behind < end && is_letter(*behind); )
            behind++;
        if (behind - name != 6 || lower(name[0]) != 'o' ||
            lower(name[1]) != 'p')
            continue;
        struct attributes option = { behind, behind };
        while (option.to < end && *option.to != '>')
            option.to++;
        chosen = attribute(p, &option, "selected", no, sizeof(no));
        s = option.to;
        if ((found && !chosen) || s == end)
            continue;
        found = 1;
        const char *to = s + 1;
        while (to < end && *to != '<')
            to++;
        if (!attribute(p, &option, "value", value, LINK_SIZE))
            text_of(p, s + 1, to, 0, value, LINK_SIZE);
    }
    if (found)
        new_control(p, HIDDEN, a, value);
}

/* ---- tags ------------------------------------------------------------------ */

/* Everything here that needs much room, for a moment. */
static char value[LINK_SIZE];

static void begin_link(struct page *p, int tag, const struct attributes *a)
{
    static const char script[] = "javascript:";
    int i = nearest(p, LINKED, -1);
    if (attribute(p, a, "name", value, sizeof(value)))
        add_name(p, value);
    if (!attribute(p, a, "href", value, sizeof(value)))
        return;
    if (i >= 0)                         /* one can't be in another */
        leave(p, i);
    for (i = 0; script[i] && lower(value[i]) == script[i]; i++)
        ;
    if (!script[i])                     /* it would do nothing */
        return;
    struct open *o = enter(p, tag);
    if (o)
        o->number = new_link(p, value);
    p->bare = 0;
    look_at_open(p);
}

static void add_picture(struct page *p, const struct attributes *a)
{
    attribute(p, a, "alt", value, sizeof(value));
    if (*value)
        add_object(p, -1, value, text_width(SMALL, value) + 8);
    else
        p->bare = 1;
}

/* Another page takes the place of this one after some seconds, or its letters
 * are said to be special ones. */
static void read_meta(struct page *p, const struct attributes *a)
{
    if (attribute(p, a, "charset", value, sizeof(value)) && !p->looked)
        html_charset(p, value);
    if (!attribute(p, a, "content", value, sizeof(value)))
        return;
    const char *s = value;
    if (is_attribute(p, a, "http-equiv", "content-type") && !p->looked)
        html_charset(p, value);
    if (!is_attribute(p, a, "http-equiv", "refresh"))
        return;
    while (*s && *s != ';' && *s != ',')
        s++;
    while (*s == ';' || *s == ',' || *s == ' ')
        s++;
    if (lower(s[0]) == 'u' && lower(s[1]) == 'r' && lower(s[2]) == 'l') {
        const char *equals = strchr(s, '=');
        if (equals)
            for (s = equals + 1; *s == ' '; )
                s++;
    }
    if (*s == '\'' || *s == '"')
        s++;
    char *end = value + strlen(value);
    if (end > s && (end[-1] == '\'' || end[-1] == '"'))
        end[-1] = '\0';
    if (*s)
        add_link(p, "This page leads on to ", s, s);
}

static void add_frame(struct page *p, const struct attributes *a)
{
    char name[80];
    if (!attribute(p, a, "src", value, sizeof(value)) || !*value)
        return;
    if (!attribute(p, a, "title", name, sizeof(name)) || !*name)
        attribute(p, a, "name", name, sizeof(name));
    add_link(p, "A part of this page: ", *name ? name : value, value);
}

static void begin_list(struct page *p, int tag, const struct attributes *a)
{
    int first = number_of(p, a, "start", 1);
    block_tag(p, nearest(p, LIST, -1) < 0 ? PARAGRAPH_GAP : 0);
    struct open *o = enter(p, tag);
    if (o) {
        o->left = INDENT;
        o->number = first;
    }
    look_at_open(p);
}

static void begin_item(struct page *p, const struct attributes *a)
{
    int list = nearest(p, LIST, -1), deep = 0;
    if (list >= 0)
        leave_to(p, list + 1);
    new_block(p, 2);
    for (int i = 0; i < list; i++)
        deep += kind_of(p, i) == LIST;
    if (list >= 0 && tags[p->open[list].tag].value) {
        int n = number_of(p, a, "value", p->open[list].number);
        snprintf(p->mark, sizeof(p->mark), "%d.", n);
        p->open[list].number = n + 1;
    } else {
        snprintf(p->mark, sizeof(p->mark), deep % 2 ? "–" : "•");
    }
}

/* A term, or with `indent` what it means. */
static void begin_term(struct page *p, int indent)
{
    int i = nearest(p, TERMS, -1);
    if (i >= 0) {
        leave_to(p, i + 1);
        p->open[i].left = (unsigned char)indent;
        look_at_open(p);
    }
    new_block(p, indent ? 1 : 4);
}

static void begin_font(struct page *p, int tag, const struct attributes *a)
{
    char size[8];
    struct open *o = enter(p, tag);
    if (o && attribute(p, a, "size", size, sizeof(size)) &&
        (size[0] == '+' ? size[1] >= '2' : size[0] >= '5'))
        o->style = BIG;
    look_at_open(p);
}

static void start_tag(struct page *p, int tag, const struct attributes *a)
{
    const struct tag *t = &tags[tag];
    int align = align_of(p, a), i;
    struct open *o = 0;
    switch (t->kind) {
    case STYLED:
        if ((o = enter(p, tag)))
            o->style = t->value;
        break;
    case LINKED:
        begin_link(p, tag, a);
        return;
    case FONT:
        begin_font(p, tag, a);
        return;
    case QUOTED:
        add_text(p, "“");
        return;
    case PARAGRAPH:
        block_tag(p, PARAGRAPH_GAP);
        p->line_align = align;
        return;
    case BLOCK:
        new_block(p, t->value);
        return;
    case DIVISION:
        /* Only those that say where their text goes matter. Others in them are
         * counted, to know whose end it is. */
        new_block(p, 0);
        i = nearest(p, DIVISION, tag);
        if (t->value)
            align = CENTRED;
        if (align && (o = enter(p, tag)))
            o->align = (unsigned char)align;
        else if (i >= 0)
            p->open[i].number++;
        break;
    case HEADING:
        block_tag(p, heading_gaps[t->value][0]);
        if ((o = enter(p, tag))) {
            o->style = t->value == 1 ? BIG | THICK :
                       t->value == 2 ? BIG : THICK;
            o->align = (unsigned char)align;
        }
        break;
    case LINE_BREAK:
        p->breaks++;
        p->space = p->column = 0;
        return;
    case RULE:
        block_tag(p, PARAGRAPH_GAP);
        begin(p);
        PUT(p, C_RULE, 0);
        new_block(p, PARAGRAPH_GAP);
        return;
    case LIST:
        begin_list(p, tag, a);
        return;
    case ITEM:
        begin_item(p, a);
        return;
    case TERMS:
        block_tag(p, PARAGRAPH_GAP);
        enter(p, tag);
        break;
    case TERM:
    case MEANING:
        begin_term(p, t->kind == TERM ? 0 : INDENT);
        return;
    case QUOTE:
        block_tag(p, PARAGRAPH_GAP);
        if ((o = enter(p, tag)))
            o->left = o->right = INDENT;
        break;
    case WRITTEN:
        block_tag(p, PARAGRAPH_GAP);
        if ((o = enter(p, tag)))
            o->style = CODE | EXACT;
        p->after_return = 2;            /* a line end here doesn't count */
        p->column = 0;
        break;
    case TABLE:
        begin_table(p, tag);
        return;
    case ROW:
        if (in_table(p)) {
            table_now(p)->next = 0;
            table_now(p)->new_row = 1;
        } else {
            new_block(p, 0);
        }
        return;
    case CELL:
        begin_cell_tag(p, tag, a);
        return;
    case CAPTION:
        in_table(p);
        return;
    case PICTURE:
        add_picture(p, a);
        return;
    case FRAME:
        add_frame(p, a);
        return;
    case META:
        read_meta(p, a);
        return;
    case BASE:
        if (attribute(p, a, "href", value, sizeof(value)) && !p->base)
            p->base = keep(p, value);
        return;
    case FORM:
        begin_form(p, a, value);
        return;
    case INPUT:
        add_input(p, a, value);
        return;
    default:                            /* see read_inside */
        return;
    }
    look_at_open(p);
}

static void end_tag(struct page *p, int tag)
{
    const struct tag *t = &tags[tag];
    int i = nearest(p, t->kind, -1);
    switch (t->kind) {
    case STYLED:
    case FONT:
        i = nearest(p, t->kind, tag);
        /* fall through */
    case LINKED:                        /* what is in it goes on */
        if (i >= 0)
            leave(p, i);
        break;
    case QUOTED:
        add_text(p, "”");
        break;
    case HEADING:
        if (i >= 0)
            end_heading(p, i);
        break;
    case DIVISION:
        i = nearest(p, t->kind, tag);
        if (i >= 0 && --p->open[i].number < 0)
            leave_to(p, i);
        new_block(p, 0);
        break;
    case LIST:
    case TERMS:
    case QUOTE:
    case WRITTEN:
        if (i >= 0)
            leave_to(p, i);
        new_block(p, t->kind == LIST && nearest(p, LIST, -1) >= 0
                     ? 0 : PARAGRAPH_GAP);
        p->mark[0] = '\0';
        break;
    case PARAGRAPH:
        new_block(p, PARAGRAPH_GAP);
        break;
    case BLOCK:
    case TERM:
    case MEANING:
    case ITEM:
        new_block(p, t->value);
        break;
    case FORM:
        new_block(p, 0);
        p->form = -1;
        break;
    case TABLE:
        if (i >= 0) {
            leave_to(p, i);
            new_block(p, TABLE_GAP);
        }
        break;
    case ROW:
    case CELL:
    case CAPTION:
        in_table(p);
        break;
    default:
        break;
    }
}

/* ---- the source ----------------------------------------------------------- */

/* Where the tag that begins at `read` ends: the place of its >. -1 if that
 * isn't there yet. A quote only begins after an equals sign. */
static int find_tag_end(struct page *p, int *left)
{
    int i = p->read + p->seen;
    char quote = p->quote;
    for (; i < p->size && *left > 0; i++, --*left) {
        char c = p->source[i];
        if (quote == '"' || quote == '\'') {
            if (c == quote)
                quote = 0;
        } else if (c == '>') {
            p->seen = p->quote = 0;
            return i;
        } else if (quote == '=' && (c == '"' || c == '\'')) {
            quote = c;
        } else if (c == '=') {
            quote = '=';
        } else if (!is_blank(c)) {
            quote = 0;
        }
    }
    p->seen = i - p->read;
    p->quote = quote;
    return -1;
}

/* The element that isn't HTML inside has come to its end. */
static void read_inside(struct page *p)
{
    const char *from = p->source + p->start, *to = p->source + p->read;
    const struct attributes a = {
        p->source + p->tag, p->source + min(p->start - 1, p->tag + TAG_MOST)
    };
    char type[16], label[64];
    switch (tags[p->inside].kind) {
    case TITLE:
        text_of(p, from, to, 0, value, 256);
        if (!p->title)
            p->title = keep(p, value);
        break;
    case AREA:
        text_of(p, from, to, 0, value, sizeof(value));
        new_control(p, HIDDEN, &a, value);
        break;
    case PRESSED:
        if (attribute(p, &a, "type", type, sizeof(type)) &&
            !is_word(type, "submit"))
            break;
        /* Its text needn't be what it sends. */
        text_of(p, from, to, 1, label, sizeof(label));
        attribute(p, &a, "value", value, sizeof(value));
        add_button(p, &a, value, label);
        break;
    case SELECT:
        read_select(p, &a, from, to, value);
        break;
    default:
        break;
    }
}

/* Look for "</name". Returns 0 if more of the source is needed. */
static int go_past_inside(struct page *p, int *left)
{
    const char *name = tags[p->inside].name;
    int n = (int)strlen(name);
    for (; p->read < p->size && *left > 0; p->read++, --*left) {
        const char *s = p->source + p->read;
        if (*s != '<')
            continue;
        if (p->size - p->read < n + 3 && !p->ended)
            return 0;
        int i = 0;
        while (i < n && p->read + 2 + i < p->size && lower(s[2 + i]) == name[i])
            i++;
        if (i == n && s[1] == '/' && (p->read + 2 + n == p->size ||
                                      !is_letter(s[2 + n]))) {
            read_inside(p);
            p->inside = -1;
            return 1;
        }
    }
    return p->read < p->size;
}

static int go_past_comment(struct page *p, int *left)
{
    for (; p->read < p->size && *left > 0; p->read++, --*left) {
        const char *s = p->source + p->read;
        if (*s != '-')
            continue;
        if (p->size - p->read < 3)
            return p->ended ? (p->read = p->size) : 0;
        if (s[1] == '-' && s[2] == '>') {
            p->read += 3;
            p->comment = 0;
            return 1;
        }
    }
    return p->read < p->size;
}

/* At a <. Returns 0 if more of the source is needed. */
static int read_tag(struct page *p, int *left)
{
    const char *s = p->source + p->read, *behind;
    int n = p->size - p->read;
    if (n < 4 && !p->ended)
        return 0;
    if (n < 2 || (!is_letter(s[1]) && s[1] != '/' && s[1] != '!' &&
                  s[1] != '?')) {
        add_letter(p, '<');
        p->read++;
        return 1;
    }
    if (n >= 4 && memcmp(s, "<!--", 4) == 0) {
        p->read += 2;                   /* "<!-->" is a whole one */
        p->comment = 1;
        return 1;
    }
    int end = find_tag_end(p, left), ends = s[1] == '/';
    if (end < 0) {
        if (p->ended && p->read + p->seen == p->size)
            p->read = p->size;          /* half a tag is none */
        return p->read + p->seen < p->size || p->ended;
    }
    int start = p->read;
    p->read = end + 1;
    *left -= 24;
    int tag = tag_at(s + 1 + ends, p->source + end, &behind);
    if (tag < 0 && !is_letter(s[1]))
        return 1;
    struct attributes a = { behind, p->source + min(end, start + TAG_MOST) };
    if (a.from > a.to)
        a.to = a.from;
    if (ends) {
        end_tag(p, tag);
        return 1;
    }
    if (attribute(p, &a, "id", value, sizeof(value)))
        add_name(p, value);
    if (tag < 0)
        return 1;
    if (tags[tag].kind >= SKIPPED) {
        /* Its attributes will be needed when all of it is there. */
        p->inside = tag;
        p->tag = (int)(behind - p->source);
        p->start = p->read;
        return 1;
    }
    start_tag(p, tag, &a);
    return 1;
}

/* All of it is read. */
static void finish(struct page *p)
{
    leave_to(p, 0);
    nothing_waits(p);
    p->mark[0] = '\0';
    if (p->cut || p->full) {
        new_block(p, 2 * PARAGRAPH_GAP);
        add_text(p, "The rest of this page isn't shown.");
    }
    p->done = 1;
    start_lines(p);
}

/* Read a little. Returns 0 if more of the source is needed for that. */
static int read_some(struct page *p)
{
    int left = STEP, more = 1;
    while (left > 0 && more && !p->failed) {
        if (p->read == p->size || p->full) {
            if (p->ended || p->full)
                finish(p);
            return p->done;
        }
        if (p->inside >= 0) {
            more = go_past_inside(p, &left);
        } else if (p->comment) {
            more = go_past_comment(p, &left);
        } else if (p->source[p->read] == '<' && !p->plain) {
            more = read_tag(p, &left);
        } else {
            const char *s = p->source + p->read;
            int n = p->size - p->read;
            unsigned c;
            if (!p->ended && ((*s & 0x80 && n < 4) ||
                              (*s == '&' && n < ENTITY + 1)))
                return 0;
            if (p->plain && *s == '&') {
                c = '&';
                n = 1;
            } else {
                n = next_letter(p, s, n, &c);
            }
            add_letter(p, c);
            p->read += n;
            left -= n;
        }
    }
    return more;
}

/* ---- what others call ------------------------------------------------------ */

struct page *html_new(int plain)
{
    struct page *p = malloc(sizeof(*p));
    if (!p)
        return 0;
    memset(p, 0, sizeof(*p));
    p->plain = plain;
    p->inside = p->form = -1;
    look_at_open(p);
    p->block = 1;
    keep(p, "");
    if (p->failed) {
        html_free(p);
        return 0;
    }
    return p;
}

void html_free(struct page *p)
{
    if (!p)
        return;
    for (int i = 0; i < p->control_list.count; i++)
        free(p->controls[i].value);
    free(p->source);
    free(p->contents);
    free(p->strings);
    free(p->links);
    free(p->places);
    free(p->objects);
    free(p->tables);
    free(p->controls);
    free(p->forms);
    free(p->lines);
    free(p);
}

/* All but these are UTF-8, or the fonts have nothing of them. */
void html_charset(struct page *p, const char *name)
{
    static const char *const known[] = { "8859-1", "1252", "latin1" };
    p->looked = *name != 0;
    p->windows = 0;
    for (; *name; name++) {
        for (int i = 0; i < 3; i++) {
            const char *s = known[i];
            int n = 0;
            while (s[n] && lower(name[n]) == s[n])
                n++;
            p->windows |= !s[n];
        }
    }
}

void html_add(struct page *p, const char *bytes, int n)
{
    if (n > SOURCE_MOST - p->size) {
        n = SOURCE_MOST - p->size;
        p->cut = 1;
    }
    if (n <= 0 || p->ended)
        return;
    p->source = room_for(p, p->source, &p->room, p->size + n, 1);
    if (p->failed)
        return;
    memcpy(p->source + p->size, bytes, (size_t)n);
    p->size += n;
}

void html_end(struct page *p)
{
    p->ended = 1;
}

enum page_state html_work(struct page *p)
{
    if (!p->failed && !p->done && !read_some(p) && !p->ended)
        return p->failed ? HTML_FAILED : HTML_WAITS;
    else if (!p->failed && p->done && !p->laid_out)
        make_lines(p);
    return p->failed ? HTML_FAILED : p->laid_out ? HTML_READY : HTML_WORKS;
}

const char *html_source(const struct page *p, int *size)
{
    *size = p->size;
    return p->source;
}

const char *html_title(const struct page *p)
{
    return p->strings + p->title;
}

const char *html_base(const struct page *p)
{
    return p->strings + p->base;
}

const char *html_link(const struct page *p, int link)
{
    return p->strings + p->links[link];
}

/* ---- forms ---------------------------------------------------------------- */

const struct control *html_control(const struct page *p, int i)
{
    return i >= 0 && i < p->control_list.count ? &p->controls[i] : 0;
}

int html_type(struct page *p, int control, const char *text)
{
    struct control *c = &p->controls[control];
    size_t n = strlen(text) + 1;
    char *new = malloc(n);
    if (!new)
        return 0;
    memcpy(new, text, n);
    free(c->value);
    c->value = new;
    return 1;
}

static int same_name(const struct page *p, int a, int b)
{
    return strcmp(p->strings + p->controls[a].name,
                  p->strings + p->controls[b].name) == 0;
}

void html_tick(struct page *p, int control)
{
    struct control *c = &p->controls[control];
    if (c->kind == BOX)
        c->on = !c->on;
    if (c->kind != CHOICE)
        return;
    for (int i = 0; i < p->control_list.count; i++) {
        struct control *other = &p->controls[i];
        if (other->kind == CHOICE && other->form == c->form &&
            same_name(p, i, control))
            other->on = 0;
    }
    c->on = 1;
}

/* Put a text behind what is there, in the way that it is written in addresses.
 * Returns 0 if there is no room for it. */
static int add_coded(char to[LINK_SIZE], int *n, char before, const char *s)
{
    static const char digits[] = "0123456789ABCDEF";
    if (*n + 2 > LINK_SIZE)
        return 0;
    to[(*n)++] = before;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (*n + 4 > LINK_SIZE)
            return 0;
        if (is_letter(c) || is_digit(c) || strchr("*-._", c)) {
            to[(*n)++] = (char)c;
        } else if (c == ' ') {
            to[(*n)++] = '+';
        } else {
            to[(*n)++] = '%';
            to[(*n)++] = digits[c >> 4];
            to[(*n)++] = digits[c & 15];
        }
    }
    to[*n] = '\0';
    return 1;
}

int html_query(const struct page *p, int control, char to[LINK_SIZE])
{
    int form = p->controls[control].form, n = 0;
    int button = p->controls[control].kind == BUTTON ? control : -1;
    char before = '?';
    if (form < 0 || p->forms[form].post)
        return -1;
    const char *action = p->strings + p->forms[form].action;
    while (action[n] && action[n] != '?' && action[n] != '#') {
        to[n] = action[n];
        n++;
    }
    to[n] = '\0';
    for (int i = 0; i < p->control_list.count; i++) {
        const struct control *c = &p->controls[i];
        const char *name = p->strings + c->name;
        if (c->form != form)
            continue;
        if (c->kind == BUTTON && button < 0)
            button = i;                 /* Enter is for the first one */
        if (!*name || (c->kind == BUTTON && i != button) ||
            ((c->kind == BOX || c->kind == CHOICE) && !c->on))
            continue;
        if (!add_coded(to, &n, before, name) ||
            !add_coded(to, &n, '=', c->value))
            return 0;
        before = '&';
    }
    return 1;
}
