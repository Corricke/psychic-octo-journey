#include "draw.h"
#include "pdf.h"

/* The fonts: from the drawings to dots, and text made of them. */

/* No font has more rows than the system font, and none has a character wider
 * than 15 dots. */
#define ROWS       LETTER_ROWS
#define CHARACTERS 960          /* of all fonts together, and so many */
#define OTHERS     120          /* of one that aren't in latin[] */

struct glyph {
    unsigned short code, width;         /* with the free dot at the right */
    unsigned short rows[ROWS];          /* the leftmost dot: highest bit */
};

/* One font after the other. The first one of each is shown for characters that
 * it hasn't got. */
static struct glyph glyphs[CHARACTERS];
/* For quick access: the places in its glyphs of the first ones, and those of
 * all others in the order of their codes. */
static unsigned short latin[FONTS][0x180], others[FONTS][OTHERS];

static struct font {
    const char *const *drawing;
    int drawn;                  /* rows in the drawing */
    int above;                  /* and over it, for the accents of capitals */
    int capitals;               /* their height */
    int height;                 /* of a line */
    int gap;                    /* the free dots between two characters, if
                                 * the drawings don't have them */
    struct glyph *glyphs;
    unsigned short *latin, *others;
    int count, more;            /* of all, and of the others */
} fonts[FONTS] = {
    { font_system_drawing, 12, 3, 9, SYSTEM_HEIGHT, 1, 0, latin[SYSTEM],
      others[SYSTEM], 0, 0 },
    { font_small_drawing, 9, 2, 7, SMALL_HEIGHT, 1, 0, latin[SMALL],
      others[SMALL], 0, 0 },
    { font_terminal_drawing, 10, 0, 8, TERMINAL_HEIGHT, 0, 0,
      latin[TERMINAL], others[TERMINAL], 0, 0 },
};

/* ---- loading ------------------------------------------------------------ */

/*
 * The letters that are put together: each one, what it consists of, and the
 * accent. That goes one free row above the letter, or below its foot, or in
 * the case of ' beside it. The i and the j lose their dots.
 */
static const char composed[] =
    "ÀA` ÁA´ ÂAˆ ÃA˜ ÄA¨ ÅA˚ ÇC¸ ÈE` ÉE´ ÊEˆ ËE¨ ÌI` ÍI´ ÎIˆ ÏI¨ ÑN˜ ÒO` ÓO´ "
    "ÔOˆ ÕO˜ ÖO¨ ÙU` ÚU´ ÛUˆ ÜU¨ ÝY´ àa` áa´ âaˆ ãa˜ äa¨ åa˚ çc¸ èe` ée´ êeˆ "
    "ëe¨ ìı` íı´ îıˆ ïı¨ ñn˜ òo` óo´ ôoˆ õo˜ öo¨ ùu` úu´ ûuˆ üu¨ ýy´ ÿy¨ ĀA¯ "
    "āa¯ ĂA˘ ăa˘ ĄA˛ ąa˛ ĆC´ ćc´ ĈCˆ ĉcˆ ĊC˙ ċc˙ ČCˇ čcˇ ĎDˇ ďd' ĒE¯ ēe¯ ĔE˘ "
    "ĕe˘ ĖE˙ ėe˙ ĘE˛ ęe˛ ĚEˇ ěeˇ ĜGˆ ĝgˆ ĞG˘ ğg˘ ĠG˙ ġg˙ ĢG, ģg´ ĤHˆ ĥhˆ ĨI˜ "
    "ĩı˜ ĪI¯ īı¯ ĬI˘ ĭı˘ ĮI˛ įi˛ İI˙ ĴJˆ ĵȷˆ ĶK, ķk, ĹL´ ĺl´ ĻL, ļl, ĽL' ľl' "
    "ŃN´ ńn´ ŅN, ņn, ŇNˇ ňnˇ ŌO¯ ōo¯ ŎO˘ ŏo˘ ŐO˝ őo˝ ŔR´ ŕr´ ŖR, ŗr, ŘRˇ řrˇ "
    "ŚS´ śs´ ŜSˆ ŝsˆ ŞS¸ şs¸ ŠSˇ šsˇ ŢT¸ ţt¸ ŤTˇ ťt' ŨU˜ ũu˜ ŪU¯ ūu¯ ŬU˘ ŭu˘ "
    "ŮU˚ ůu˚ ŰU˝ űu˝ ŲU˛ ųu˛ ŴWˆ ŵwˆ ŶYˆ ŷyˆ ŸY¨ ŹZ´ źz´ ŻZ˙ żz˙ ŽZˇ žzˇ ȘS, "
    "șs, ȚT, țt,";

/* The next character of s, which moves on; a byte that isn't UTF-8 counts as
 * one that no font has. 0 at the end. */
static unsigned next(const char **s, int *n)
{
    uint32_t c;
    if (*n <= 0)
        return 0;
    int length = utf8_get(*s, (unsigned)*n, &c);
    if (length == 0) {
        c = 0xFFFD;
        length = 1;
    }
    *s += length;
    *n -= length;
    return c;
}

/* Where it is in others[], or -1. */
static int find_other(const struct font *f, unsigned c)
{
    int low = 0, high = f->more;        /* it is from one to before the other */
    while (low < high) {
        int middle = (low + high) / 2;
        unsigned code = f->glyphs[f->others[middle]].code;
        if (code == c)
            return middle;
        if (code < c)
            low = middle + 1;
        else
            high = middle;
    }
    return -1;
}

static int place(const struct font *f, unsigned c)
{
    if (c < 0x180)
        return f->latin[c];
    int i = find_other(f, c);
    return i < 0 ? 0 : f->others[i];
}

static struct glyph *add(struct font *f, unsigned code, int width)
{
    struct glyph *g = &f->glyphs[++f->count];
    if (g == glyphs + CHARACTERS || (code >= 0x180 && f->more == OTHERS)) {
        puts("the desktop can't start: its fonts have got more characters, and "
             "text.c needs more room for them\n");
        exit(1);
    }
    g->code = (unsigned short)code;
    g->width = (unsigned short)width;
    if (code < 0x180) {
        f->latin[code] = (unsigned short)f->count;
        return g;
    }
    int i = f->more++;
    for (; i > 0 && f->glyphs[f->others[i - 1]].code > code; i--)
        f->others[i] = f->others[i - 1];
    f->others[i] = (unsigned short)f->count;
    return g;
}

/* A letter with its accent. */
static void compose(struct font *f, unsigned code, unsigned base,
                    unsigned accent)
{
    const struct glyph *l = &f->glyphs[place(f, base)];
    const struct glyph *a = &f->glyphs[place(f, accent)];
    int rows = f->above + f->drawn, width = max(l->width, a->width);
    int top = 0, first = 0, last = rows - 1;

    if (accent == '\'') {
        struct glyph *g = add(f, code, l->width + a->width);
        for (int i = 0; i < rows; i++)
            g->rows[i] = l->rows[i] | a->rows[i] >> l->width;
        return;
    }

    while (!l->rows[top])
        top++;
    while (!a->rows[first])
        first++;
    while (!a->rows[last])
        last--;

    struct glyph *g = add(f, code, width);
    int left = (width - l->width) / 2, y;
    for (int i = 0; i < rows; i++)
        g->rows[i] = l->rows[i] >> left;
    if (accent == 0xB8 || accent == 0x2DB || accent == ',') {
        y = f->above + f->capitals;
    } else {
        y = top - 1 - (last - first + 1);
        /* No room above a capital: it gives up a row that is the same as
         * the one before it. */
        for (int i = top + 1; y < 0 && i < top + 5; i++) {
            if (g->rows[i] == g->rows[i - 1]) {
                for (; i > 0; i--)
                    g->rows[i] = g->rows[i - 1];
                y++;
                break;
            }
        }
        y = max(y, 0);
    }
    /* The one of a and e hangs from their right end. */
    left = accent == 0x2DB ? width - a->width : (width - a->width) / 2;
    for (int i = first; i <= last && y < rows; i++, y++)
        g->rows[y] |= a->rows[i] >> left;
}

static void load(struct font *f)
{
    for (const char *const *line = f->drawing; *line; line += f->drawn + 1) {
        const char *names = *line;
        int n = (int)strlen(names), column = 0;
        unsigned code;
        while ((code = next(&names, &n)) != 0) {
            if (code == ' ')
                continue;
            if (code == 0x2423)         /* the sign for a space */
                code = ' ';
            int width = 0;
            for (const char *s = line[1] + column; *s && *s != ' '; s++)
                width++;
            struct glyph *g = add(f, code, width + f->gap);
            for (int i = 0; i < f->drawn; i++)
                for (int x = 0; x < width; x++)
                    if (line[1 + i][column + x] == '#')
                        g->rows[f->above + i] |= 0x8000 >> x;
            column += width + 1;
        }
    }

    f->latin[0xA0] = f->latin[' '];
}

void load_fonts(void)
{
    struct glyph *free = glyphs;
    for (int i = 0; i < FONTS; i++) {
        struct font *f = &fonts[i];
        const char *s = composed;
        /* The terminal's font has all its letters as they are. */
        int n = i == TERMINAL ? 0 : (int)sizeof(composed) - 1;
        unsigned code;
        f->glyphs = free;
        load(f);
        f->glyphs[0] = f->glyphs[place(f, i == TERMINAL ? 0x25A0 : 0x25A1)];
        while ((code = next(&s, &n)) != 0) {
            unsigned base = next(&s, &n);
            compose(f, code, base, next(&s, &n));
            next(&s, &n);
        }
        free += f->count + 1;
    }
}

/* ---- text --------------------------------------------------------------- */

int line_height(int font)
{
    return fonts[font].height;
}

int char_width(int font, unsigned c)
{
    return fonts[font].glyphs[place(&fonts[font], c)].width;
}

int bytes_width(int font, const char *s, int n)
{
    unsigned c;
    int width = 0;
    while ((c = next(&s, &n)) != 0)
        width += char_width(font, c);
    return width;
}

int text_width(int font, const char *s)
{
    return bytes_width(font, s, (int)strlen(s));
}

int bytes_that_fit(int font, const char *s, int n, int width)
{
    const char *start = s, *end = s;
    unsigned c;
    while ((c = next(&s, &n)) != 0) {
        width -= char_width(font, c);
        if (width < 0)
            break;
        end = s;
    }
    return (int)(end - start);
}

int byte_at(int font, const char *s, int n, int x)
{
    const char *start = s, *end = s;
    unsigned c;
    while ((c = next(&s, &n)) != 0) {
        int width = char_width(font, c);
        if (x < width / 2 + 1)
            break;
        x -= width;
        end = s;
    }
    return (int)(end - start);
}

/* The row below the accent of a letter, or 0. */
static int below_accent(const struct font *f, const struct glyph *g)
{
    int accent = 0;
    for (int i = 1; i < f->above + f->capitals; i++)
        if (!g->rows[i] && (g->rows[i - 1] || accent == i - 1))
            accent = i;
    return accent;
}

/* A row of a letter in bold, which is a dot wider. */
static unsigned bold_row(int font, const struct glyph *g, int i, int accent)
{
    unsigned bits = (unsigned)g->rows[i] << 16, more = bits >> 1;
    /* Two dots above a letter stay two: see draw_cells. */
    if (font == TERMINAL || i < accent)
        more &= ~(bits << 1);
    if (font == TERMINAL)
        more &= 0xF8000000;
    return bits | more;
}

/* ---- text on paper ------------------------------------------------------ */

int letter_foot(int font)
{
    return fonts[font].above + fonts[font].capitals;
}

int letter_dots(int font, int look, int number, unsigned rows[ROWS],
                unsigned *c)
{
    const struct font *f = &fonts[font];
    const struct glyph *g = &f->glyphs[number < 0x180 ? f->latin[number]
                                       : f->others[number - 0x180]];
    *c = !number ? 0xFFFD : number < 0x180 ? (unsigned)number : g->code;
    for (int i = 0, accent = below_accent(f, g); i < ROWS; i++) {
        rows[i] = look == IN_BOLD ? bold_row(font, g, i, accent)
                                  : (unsigned)g->rows[i] << 16;
        if (look >= GREY_EVEN)
            rows[i] &= (i + look - GREY_EVEN) & 1 ? 0x55555555 : 0xAAAAAAAA;
    }
    return g->width + (look == IN_BOLD && font != TERMINAL);
}

/* A letter there is one of the text if all of it can be seen. What an edge has
 * cut through is only dots, as well as white ones. */
static int write_text(int font, int x, int y, const char *s, int n, int bold,
                      int color)
{
    const struct font *f = &fonts[font];
    struct letter l = { font, bold ? IN_BOLD : AS_IT_IS, 0, 0, 0 };
    unsigned rows[ROWS];
    while ((l.c = next(&s, &n)) != 0) {
        const struct glyph *g = &f->glyphs[place(f, l.c)];
        int first = 0, last = ROWS - 1, w;
        unsigned all = 0;
        l.number = l.c < 0x180 ? (int)l.c : find_other(f, l.c) + 0x180;
        if (g == f->glyphs)
            l.number = 0;
        l.width = g->width + (bold && font != TERMINAL);
        while (last > 0 && !g->rows[last])
            last--;
        while (first < last && !g->rows[first])
            first++;
        for (int i = first; i <= last; i++)
            all |= g->rows[i];
        /* The dot at the right of a letter is free, but not that of a block. */
        w = l.width - !(all >> (16 - g->width) & 1);
        struct rect r = seen_part(x, y + first, w, last + 1 - first);
        if (color == GREY)              /* the dots go on in the next one */
            l.look = (r.x + r.y - first) & 1 ? GREY_ODD : GREY_EVEN;
        if (color != WHITE && r.w == w && r.h == last + 1 - first) {
            pdf_letter(&l, r.x, r.y - first);
        } else {
            letter_dots(font, bold ? IN_BOLD : AS_IT_IS, l.number, rows, &all);
            for (int i = first; i <= last; i++)
                draw_row(x, y + i, rows[i], color);
        }
        x += l.width;
    }
    return x;
}

/* ---- drawing text ------------------------------------------------------- */

int draw_bytes(int font, int x, int y, const char *s, int n, int color)
{
    const struct font *f = &fonts[font];
    int rows = f->above + f->drawn;
    unsigned c;
    if (on_paper)
        return write_text(font, x, y, s, n, 0, color);
    while ((c = next(&s, &n)) != 0) {
        const struct glyph *g = &f->glyphs[place(f, c)];
        if (is_seen(x, y, g->width, rows))
            for (int i = 0; i < rows; i++)
                if (g->rows[i])
                    draw_row(x, y + i, (unsigned)g->rows[i] << 16, color);
        x += g->width;
    }
    return x;
}

/* The line below a letter, from the dot before the letter on: it leaves out
 * where something hangs down, and the dots beside that. */
static unsigned line_below(const struct font *f, const struct glyph *g,
                           int width, int bold)
{
    unsigned below = 0;
    for (int i = f->above + f->capitals; i < f->above + f->drawn; i++)
        below |= (unsigned)g->rows[i] << 15;
    if (bold)
        below |= below >> 1;
    below |= below << 1 | below >> 1;
    return ~below & ~(0x7FFFFFFF >> width);
}

int draw_styled(int font, int x, int y, const char *s, int n, int style)
{
    const struct font *f = &fonts[font];
    int rows = f->above + f->drawn, foot = f->above + f->capitals;
    int bold = style & BOLD, wider = bold && font != TERMINAL;
    int start = x, dots = 0;
    unsigned c;

    /* If hardly anything would be left of the line, as below "gypy", it is
     * further down instead. */
    if (style & UNDERLINED) {
        const char *next_one = s;
        int left = n, all = 0;
        while ((c = next(&next_one, &left)) != 0) {
            const struct glyph *g = &f->glyphs[place(f, c)];
            int width = g->width + wider;
            for (unsigned l = line_below(f, g, width, bold) << 1; l; l <<= 1)
                dots += l >> 31;
            all += width;
        }
        dots = dots * 2 > all ? dots : 0;
    }

    if (on_paper)
        write_text(font, x, y, s, n, bold, BLACK);
    while ((c = next(&s, &n)) != 0) {
        const struct glyph *g = &f->glyphs[place(f, c)];
        int width = g->width + wider;
        int accent = bold ? below_accent(f, g) : 0;
        for (int i = 0; i < rows && !on_paper; i++)
            if (g->rows[i])
                draw_row(x, y + i, bold ? bold_row(font, g, i, accent)
                         : (unsigned)g->rows[i] << 16, BLACK);
        if (dots) {
            unsigned line = line_below(f, g, width, bold);
            draw_row(x - 1, y + foot + 1, ~line & 0x80000000, WHITE);
            draw_row(x, y + foot + 1, line << 1, BLACK);
        }
        x += width;
    }
    if (style & UNDERLINED && !dots)
        fill(start, y + rows + 1, x - start, 1, BLACK);
    return x;
}

int draw_text(int font, int x, int y, const char *s, int color)
{
    return draw_bytes(font, x, y, s, (int)strlen(s), color);
}

void draw_text_in(int font, int x, int y, int width, const char *s, int color,
                  int where)
{
    static const char ellipsis[] = "…";
    /* The free dot after the last character doesn't count. */
    int all = text_width(font, s) - 1;
    if (all > width) {
        int room = width + 1 - text_width(font, ellipsis);
        int length = (int)strlen(s), end = all + 1;     /* its width */
        int start = bytes_that_fit(font, s, length, room / 2);
        while (start > 0 && s[start - 1] == ' ')
            start--;
        x = draw_bytes(font, x, y, s, start, color);
        x = draw_text(font, x, y, ellipsis, color);
        room -= bytes_width(font, s, start);
        while (length > 0 && (end > room || *s == ' '))
            end -= char_width(font, next(&s, &length));
        draw_text(font, x, y, s, color);
        return;
    }
    if (where == CENTER)
        x += (width - all) / 2;
    else if (where == RIGHT)
        x += width - all;
    draw_text(font, x, y, s, color);
}

int bytes_in_line(int font, const char *s, int n, int width)
{
    const char *second = s;
    int line = 0;
    while (line < n && s[line] != '\n')
        line++;
    int fits = bytes_that_fit(font, s, line, width + 1), end = fits;
    if (fits == line)
        return line;
    while (end > 0 && s[end] != ' ')    /* back to the end of a word */
        end--;
    if (end > 0)
        return end;
    next(&second, &line);               /* one character at least */
    return max(fits, (int)(second - s));
}

int draw_paragraph(int font, int x, int y, int width, const char *s,
                   int height_only)
{
    int start = y;
    while (*s) {
        int n = bytes_in_line(font, s, (int)strlen(s), width);
        if (!height_only)
            draw_bytes(font, x, y, s, n, BLACK);
        y += line_height(font);
        s += n;
        if (*s == ' ' || *s == '\n')
            s++;
    }
    return y - start;
}

void draw_list(const struct rect *r, int foot, const char *chosen, int color)
{
    int x = r->x + r->w - 14;
    /* With a shadow, as the menu that it is a part of. */
    fill(r->x + 2, r->y + r->h - 1, r->w - 2, 1, BLACK);
    fill(r->x + r->w - 1, r->y + 2, 1, r->h - 2, BLACK);
    frame(r->x, r->y, r->w - 1, r->h - 1);
    draw_text_in(SYSTEM, r->x + 8, foot - 12, r->w - 32, chosen, color, LEFT);
    for (int i = 0; i < 4; i++)
        fill(x - 3 + i, r->y + r->h / 2 - 2 + i, 7 - 2 * i, 1, color);
}

unsigned cell_char(unsigned char c)
{
    return fonts[TERMINAL].glyphs[1 + c].code;
}

void draw_cells(int x, int y, const unsigned char *s, int n, int style)
{
    const struct glyph *table = fonts[TERMINAL].glyphs + 1;
    unsigned flip = style & CELL_INVERSE ? 0xFFFFFFFF : 0;
    if (!is_seen(x, y, n * TERMINAL_WIDTH, TERMINAL_HEIGHT))
        return;
    /* Five of them at a time, in one word. */
    for (int done = 0; done < n; done += 5) {
        int some = n - done < 5 ? n - done : 5;
        unsigned mask = 0xFFFFFFFF << (32 - some * TERMINAL_WIDTH);
        for (int i = 0; i < TERMINAL_HEIGHT; i++) {
            unsigned bits = 0;
            for (int k = 0; k < some; k++) {
                unsigned row = (unsigned)table[s[done + k]].rows[i] << 16;
                /* Twice as wide, but where a gap would be filled. That to
                 * the next letter is the last column. */
                if (style & CELL_BOLD)
                    row |= row >> 1 & ~(row << 1) & 0xF8000000;
                bits |= row >> k * TERMINAL_WIDTH;
            }
            bits ^= flip;
            draw_row(x + done * TERMINAL_WIDTH, y + i, ~bits & mask, WHITE);
            draw_row(x + done * TERMINAL_WIDTH, y + i, bits & mask, BLACK);
        }
    }
}
