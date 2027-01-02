#include "canvas.h"
#include "pdf.h"

/*
 * The file consists of numbered objects, and has a table at its end that says
 * where each of them begins. A page is an object that names its contents, which
 * are pieces of text with commands in them, and its pictures and links. These
 * come between two pieces, as an object can't be inside of another.
 *
 * Letters and shapes are made of rectangles. All of one letter, and all shapes
 * of a page, are one path: if each rectangle was filled by itself, most
 * programs would show fine white lines between them wherever their edges aren't
 * between two dots of the other screen. Our letters are fonts of "Type 3",
 * where each letter is a drawing.
 */

/* These have fixed numbers, as others name them before they are written. */
enum { CATALOG = 1, PAGES, INFO, LETTERS, FIRST_NUMBER, FREE };
/* What others need to know of an object, in the highest bits of its place. */
enum { PLAIN, PAGE, PICTURE, LINK };
#define PLACE_BITS 30
#define FILE_MOST 1000000000    /* bytes */

#define ONE 1000000             /* numbers can have six decimals */
#define PARTS 2                 /* of a font: a string consists of bytes, so
                                 * there are 256 letters in each */
#define SMALL_PICTURE 4096      /* bytes. Larger ones are objects */

static struct {
    int fd, failed;
    unsigned *places;           /* of the objects */
    int count, room;
    unsigned size;              /* of the file so far */
    int used;                   /* bytes in `buffer` that aren't there yet */
    int counting, length;       /* nothing is written, only counted here */

    int pages;
    int first;                  /* the first object of this page, or 0 as long
                                 * as there is nothing on it */
    unsigned began;             /* this piece of its contents: the first byte */
    struct bitmap shapes;       /* all on it that isn't somewhere else */
    int height;                 /* of the area, in dots, */
    int scale, left, bottom;    /* and where that is, in millionths */
    int open;                   /* a string has begun, */
    int font, next_x, y;        /* in this one, and would go on here */
    unsigned char letters[FONTS][LOOKS][PARTS * 256 / 8];       /* used */
} pdf;

static char buffer[512], line[200];

/* ---- bytes -------------------------------------------------------------- */

static void send(void)
{
    if (!pdf.failed && write(pdf.fd, buffer, pdf.used) != pdf.used)
        pdf.failed = 1;
    pdf.used = 0;
}

static void put_byte(int c)
{
    if (pdf.counting) {
        pdf.length++;
        return;
    }
    buffer[pdf.used++] = (char)c;
    pdf.size++;
    if (pdf.used == sizeof(buffer))
        send();
}

static void put(const char *s)
{
    while (*s)
        put_byte(*s++);
}

#define put_f(...) (snprintf(line, sizeof(line), __VA_ARGS__), put(line))

/* A number in millionths, which isn't less than 0, and a space. */
static void put_number(int v)
{
    int n = 7;
    put_f("%d", v / ONE);
    snprintf(line, sizeof(line), "%d", ONE + v % ONE);
    while (line[n - 1] == '0')
        n--;
    line[0] = '.';                      /* in the place of the 1 */
    line[n > 1 ? n : 0] = '\0';
    put(line);
    put(" ");
}

static void put_hex(unsigned v, int digits)
{
    while (digits-- > 0)
        put_byte("0123456789ABCDEF"[v >> 4 * digits & 15]);
}

/* A character in UTF-16. */
static void put_utf16(unsigned c)
{
    if (c >= 0x10000) {
        put_hex(0xD800 + ((c - 0x10000) >> 10), 4);
        c = 0xDC00 + (c & 0x3FF);
    }
    put_hex(c, 4);
}

/* ---- objects ------------------------------------------------------------ */

static void reserve(int count)
{
    if (count <= pdf.room)
        return;
    int room = count * 2 + 100;
    unsigned *places = realloc(pdf.places, (size_t)room * sizeof(*places));
    if (!places) {
        pdf.failed = 1;
        return;
    }
    pdf.places = places;
    pdf.room = room;
}

/* Without a number, it is a new one. */
static void begin_object(int number, int kind)
{
    if (!number) {
        reserve(pdf.count + 1);
        number = pdf.count++;
    }
    if (pdf.size >= FILE_MOST)
        pdf.failed = 1;
    if (!pdf.failed)
        pdf.places[number] = pdf.size | (unsigned)kind << PLACE_BITS;
    put_f("%d 0 obj\n", number);
}

static int kind_of(int number)
{
    return pdf.failed ? PLAIN : (int)(pdf.places[number] >> PLACE_BITS);
}

/* How many bytes does this write? */
static int count(void contents(void))
{
    pdf.counting = 1;
    pdf.length = 0;
    contents();
    pdf.counting = 0;
    return pdf.length;
}

/* One with any bytes in it. */
static void put_stream(int kind, const char *dictionary, void contents(void))
{
    begin_object(0, kind);
    put_f("<<%s/Length %d>>stream\n", dictionary, count(contents));
    contents();
    put("\nendstream\nendobj\n");
}

/* ---- the contents of a page --------------------------------------------- */

/* How long this piece will be, nobody knows: that is the next object. */
static void begin_contents(int number)
{
    begin_object(number, PLAIN);
    put_f("<</Length %d 0 R>>stream\n", pdf.count);
    pdf.began = pdf.size;
}

static void end_contents(void)
{
    int length = (int)(pdf.size - pdf.began);
    put("\nendstream\nendobj\n");
    begin_object(0, PLAIN);
    put_f("%d\nendobj\n", length);
}

/* What is drawn from now on has its place in this area. */
static void begin_area(void)
{
    put("q ");
    put_number(pdf.scale);
    put("0 0 ");
    put_number(pdf.scale);
    put_number(pdf.left);
    put_number(pdf.bottom);
    put("cm\n");
    pdf.font = -1;
}

/* Before anything is written for this page. */
static void begin_drawing(void)
{
    if (pdf.first)
        return;
    pdf.first = pdf.count;
    begin_contents(0);
    begin_area();
}

static void end_string(void)
{
    if (pdf.open)
        put(")Tj ET\n");
    pdf.open = 0;
}

/* All that is in the page's bitmap, as rectangles that don't overlap. Then it
 * is white again. Row 0 lies so high. */
static void put_shapes(int high)
{
    struct bitmap *b = &pdf.shapes;
    int any = 0;
    draw_into(b);
    for (int i = 0; i < b->h * WORDS(b->w); i++) {
        while (b->words[i]) {
            int y = i / WORDS(b->w), x = i % WORDS(b->w) * 32, w = 0, h = 0;
            while (!dot(b, x, y))
                x++;
            while (x + w < b->w && dot(b, x + w, y))
                w++;
            for (int k = w; k == w && y + ++h < b->h; )
                for (k = 0; k < w && dot(b, x + k, y + h); )
                    k++;
            fill(x, y, w, h, WHITE);
            put_f("%d %d %d %d re\n", x, high - y - h, w, h);
            any = 1;
        }
    }
    draw_into(0);
    put(any ? "f\n" : "");
}

/* ---- pictures ----------------------------------------------------------- */

/* The one that is being written. */
static struct {
    struct rect r;              /* this part of it, in its own dots */
    const struct bitmap *b;     /* or null: then it has */
    const unsigned char *pattern;
    int across;                 /* so many bytes make a row */
} dots;

/* Byte i of it. What isn't to be drawn is 1 there. */
static int dots_at(int i)
{
    int x = dots.r.x + i % dots.across * 8, y = dots.r.y + i / dots.across;
    int two = dots.b ? 0 : dots.pattern[y % 8] * 0x101;
    if (dots.b) {
        int size = WORDS(dots.b->w) * 4, at = x / 8;
        const unsigned char *s = (unsigned char *)dots.b->words + y * size;
        two = s[at] << 8 | (at + 1 < size ? s[at + 1] : 0);
    }
    return ~(two >> (8 - x % 8)) & 255;
}

/* So many bytes from there on are the same. */
static int same_dots(int i, int all)
{
    int n = 1;
    while (n < 128 && i + n < all && dots_at(i + n) == dots_at(i))
        n++;
    return n;
}

/* PackBits: a number below 128, and then so many bytes and one more; or one
 * above it, and a byte that is there 257 times without that number. */
static void put_dots(void)
{
    int all = dots.across * dots.r.h;
    for (int i = 0, n; i < all; i += n) {
        n = same_dots(i, all);
        if (n > 2) {
            put_byte(257 - n);
            put_byte(dots_at(i));
            continue;
        }
        while (n < 128 && i + n < all && same_dots(i + n, all) < 3)
            n++;
        put_byte(n - 1);
        for (int k = 0; k < n; k++)
            put_byte(dots_at(i + k));
    }
    put_byte(128);
}

/* A grey line, one dot wide: with dashes. As a picture, many programs would
 * show one line wider than the next. */
static void put_dashes(const struct rect *r, const unsigned char *pattern)
{
    int across = r->h == 1, from = 0, black = 0;
    /* The pattern along the line begins again after 8 dots. */
    for (int i = 0; i < 8; i++) {
        int x = r->x + (across ? i : 0), y = r->y + (across ? 0 : i);
        black |= (pattern[y % 8] >> (7 - x % 8) & 1) << i;
    }
    if (!black)
        return;
    /* A dash begins here, unless there is only one. */
    while (black != 255 &&
           (!(black >> from & 1) || black >> (from + 7) % 8 & 1))
        from++;
    put("q[");
    for (int i = 0, n = 0; i < 8; i++) {
        n++;
        if ((black >> (from + i) % 8 ^ black >> (from + i + 1) % 8) & 1) {
            put_f("%d ", n);
            n = 0;
        }
    }
    int y = pdf.height - r->y;
    put_f("]%d d ", (8 - from) % 8);
    if (across)
        put_f("%d %d.5 m %d %d.5 l S Q\n", r->x, y - 1, r->x + r->w, y - 1);
    else
        put_f("%d.5 %d m %d.5 %d l S Q\n", r->x, y, r->x, y - r->h);
}

void pdf_dots(const struct rect *r, const struct bitmap *b, int x, int y,
              const unsigned char *pattern)
{
    char text[150];
    begin_drawing();
    end_string();
    if (pattern && (r->w == 1 || r->h == 1)) {
        put_dashes(r, pattern);
        return;
    }
    dots.r = (struct rect){ r->x - x, r->y - y, r->w, r->h };
    dots.b = b;
    dots.pattern = pattern;
    dots.across = (r->w + 7) / 8;
    put_f("q %d 0 0 %d %d %d cm ", r->w, r->h, r->x,
          pdf.height - r->y - r->h);
    if (count(put_dots) <= SMALL_PICTURE) {
        put_f("BI/W %d/H %d/BPC 1/IM true/F/RL ID ", r->w, r->h);
        put_dots();
        put("\nEI Q\n");
        return;
    }
    put_f("/I%d Do Q", pdf.count + 1);
    end_contents();
    snprintf(text, sizeof(text), "/Type/XObject/Subtype/Image/Width %d"
             "/Height %d/BitsPerComponent 1/ImageMask true"
             "/Filter/RunLengthDecode", r->w, r->h);
    put_stream(PICTURE, text, put_dots);
    begin_contents(0);
}

/* ---- links -------------------------------------------------------------- */

void pdf_link(const struct rect *r, const char *address)
{
    int from_below = pdf.height - r->y;
    begin_drawing();
    end_string();
    end_contents();
    begin_object(0, LINK);
    put("<</Type/Annot/Subtype/Link/Border[0 0 0]/Rect[");
    put_number(pdf.left + r->x * pdf.scale);
    put_number(pdf.bottom + (from_below - r->h) * pdf.scale);
    put_number(pdf.left + (r->x + r->w) * pdf.scale);
    put_number(pdf.bottom + from_below * pdf.scale);
    put("]/A<</S/URI/URI(");
    for (; *address; address++) {
        int c = (unsigned char)*address;
        if (c == '(' || c == ')' || c == '\\')
            put_byte('\\');
        if (c > ' ' && c < 127) {
            put_byte(c);
        } else {                        /* others aren't allowed there */
            put_byte('%');
            put_hex((unsigned)c, 2);
        }
    }
    put(")>>>>\nendobj\n");
    begin_contents(0);
}

/* ---- letters ------------------------------------------------------------ */

/* The fonts have numbers, too: what letter_dots calls a font, a look of it, and
 * the first or the second half of its letters. */
#define ALL_FONTS (FONTS * LOOKS * PARTS)
static const struct {
    const char *size, *matrix;  /* one in the other is one dot for a dot */
} sizes[FONTS] = {
    [SYSTEM] = { "12.5", ".08" }, [SMALL] = { "10", ".1" },
    [TERMINAL] = { "10", ".1" },
};

void pdf_letter(const struct letter *l, int x, int y)
{
    int font = (l->font * LOOKS + l->look) * PARTS + l->number / 256;
    int c = l->number % 256;
    begin_drawing();
    if (font != pdf.font || x != pdf.next_x || y != pdf.y)
        end_string();
    if (!pdf.open) {
        put("BT ");
        if (font != pdf.font)
            put_f("/F%d %s Tf ", font, sizes[l->font].size);
        put_f("%d %d Td(", x, pdf.height - y - letter_foot(l->font));
    }
    /* A box stands for what the font hasn't got. Who copies the text gets what
     * it was. */
    int is_box = !l->number && l->c > ' ' && l->c != 0xFFFD;
    if (is_box) {
        put(")Tj/Span<</ActualText<FEFF");
        put_utf16(l->c);
        put(">>>BDC(");
    }
    if (c == '(' || c == ')' || c == '\\' || c == '\r')
        put_byte('\\');
    put_byte(c == '\r' ? 'r' : c);
    if (is_box)
        put(")Tj EMC(");
    pdf.letters[l->font][l->look][l->number / 8] |=
        (unsigned char)(1 << l->number % 8);
    pdf.open = 1;
    pdf.font = font;
    pdf.next_x = x + l->width;
    pdf.y = y;
}

/* The one that is being written. */
static struct {
    int font, look, part;
    int code;
} now;

/* Find the next letter of this part that is used, from now.code on. 0 if there
 * is none. */
static int next_letter(void)
{
    const unsigned char *used = pdf.letters[now.font][now.look];
    for (; now.code < 256; now.code++) {
        int number = now.part * 256 + now.code;
        if (used[number / 8] >> number % 8 & 1)
            return 1;
    }
    return 0;
}

static int letter_now(unsigned rows[LETTER_ROWS], unsigned *c)
{
    return letter_dots(now.font, now.look, now.part * 256 + now.code, rows,
                       c);
}

static void put_letter(void)
{
    unsigned rows[LETTER_ROWS], c;
    int width = letter_now(rows, &c), foot = letter_foot(now.font);
    put_f("%d 0 0 %d %d %d d1\n", width, foot - line_height(now.font), width,
          foot);
    draw_into(&pdf.shapes);
    for (int y = 0; y < LETTER_ROWS; y++)
        draw_row(0, y, rows[y], BLACK);
    put_shapes(foot);
}

/* What the letters mean, for who looks for a word or copies some text. */
static void put_meaning(void)
{
    unsigned rows[LETTER_ROWS], c;
    int left = 0, n = 0;
    for (now.code = 0; next_letter(); now.code++)
        left++;
    put("/CIDInit/ProcSet findresource begin\n12 dict begin\nbegincmap\n"
        "/CIDSystemInfo<</Registry(Adobe)/Ordering(UCS)/Supplement 0>>def\n"
        "/CMapName/Adobe-Identity-UCS def\n/CMapType 2 def\n"
        "1 begincodespacerange\n<00><FF>\nendcodespacerange\n");
    for (now.code = 0; next_letter(); now.code++) {
        if (!n) {                       /* no more than so many at a time */
            n = min(left, 100);
            put_f("%d beginbfchar\n", n);
        }
        letter_now(rows, &c);
        put("<");
        put_hex((unsigned)now.code, 2);
        put("><");
        put_utf16(c);
        put(">\n");
        left--;
        if (!--n)
            put("endbfchar\n");
    }
    put("endcmap\nCMapName currentdict/CMap defineresource pop\nend\nend");
}

/* The names of the letters that are used, with what comes after each. */
static void put_names(int first_drawing)
{
    for (now.code = 0; next_letter(); now.code++) {
        if (first_drawing)
            put_f("/c%d %d 0 R", now.code, first_drawing++);
        else
            put_f(" %d/c%d", now.code, now.code);
    }
}

/* Its letters, and then the font itself: that is the last object. */
static void put_font(void)
{
    unsigned rows[LETTER_ROWS], c;
    int first = pdf.count, foot = letter_foot(now.font), last = 0;
    for (now.code = 0; next_letter(); now.code++) {
        put_stream(PLAIN, "", put_letter);
        last = now.code;
    }
    put_stream(PLAIN, "", put_meaning);
    begin_object(0, PLAIN);
    put_f("<</Type/Font/Subtype/Type3/FontBBox[0 %d 17 %d]/FontMatrix[%s 0 0 "
          "%s 0 0]/FirstChar 0/LastChar %d/Widths[",
          foot - line_height(now.font), foot, sizes[now.font].matrix,
          sizes[now.font].matrix, last);
    for (int code = 0; code <= last; code++) {
        now.code = code;
        put_f("%d ", next_letter() && now.code == code ? letter_now(rows, &c)
                                                       : 0);
    }
    put("]/Encoding<</Type/Encoding/Differences[");
    put_names(0);
    put("]>>/CharProcs<<");
    put_names(first);
    put_f(">>/Resources<<>>/ToUnicode %d 0 R>>\nendobj\n", pdf.count - 2);
}

/* All fonts that are used, and then a list of them. */
static void put_fonts(void)
{
    int numbers[ALL_FONTS];
    for (int i = 0; i < ALL_FONTS; i++) {
        now.font = i / PARTS / LOOKS;
        now.look = i / PARTS % LOOKS;
        now.part = i % PARTS;
        now.code = numbers[i] = 0;
        if (next_letter()) {
            put_font();
            numbers[i] = pdf.count - 1;
        }
    }
    begin_object(LETTERS, PLAIN);
    put("<<");
    for (int i = 0; i < ALL_FONTS; i++)
        if (numbers[i])
            put_f("/F%d %d 0 R", i, numbers[i]);
    put(">>\nendobj\n");
}

/* ---- pages -------------------------------------------------------------- */

int pdf_page(int w, int h)
{
    struct bitmap *b = &pdf.shapes;
    if (!b->words && !new_bitmap(b, w, h))
        pdf.failed = 1;
    if (pdf.failed)
        return 0;
    int is_wide = w * PAPER_H > h * PAPER_W;
    pdf.scale = is_wide ? PAPER_W * ONE / w : PAPER_H * ONE / h;
    pdf.left = SHEET_LEFT * ONE + (PAPER_W * ONE - w * pdf.scale) / 2;
    pdf.bottom = (SHEET_H - SHEET_ABOVE) * ONE - h * pdf.scale;
    pdf.height = h;
    pdf.first = 0;
    draw_on_paper(b);
    return 1;
}

static void put_page_number(int n)
{
    char text[12];
    snprintf(text, sizeof(text), "%d", n);
    int width = text_width(SMALL, text) - 1;
    pdf.scale = ONE;
    pdf.left = (SHEET_LEFT + (PAPER_W - width) / 2) * ONE;
    pdf.bottom = (SHEET_H - SHEET_ABOVE - PAPER_H - NUMBER_GAP -
                  SMALL_HEIGHT) * ONE;
    pdf.height = SMALL_HEIGHT;
    begin_area();
    draw_on_paper(&pdf.shapes);
    draw_text(SMALL, 0, 0, text, BLACK);
    draw_into(0);
    end_string();
    put("Q");
}

/* Of the objects of this page, the first is a piece of its contents, the next
 * how long that is, and then there is perhaps a picture or a link, and the same
 * begins again. */
static void put_page(void)
{
    int end = pdf.count;
    begin_object(0, PAGE);
    put_f("<</Type/Page/Parent %d 0 R/Contents[", PAGES);
    for (int i = pdf.first; i < end; i += 3)
        put_f("%d 0 R ", i);
    if (!pdf.pages++)
        put_f("%d 0 R", FIRST_NUMBER);
    put_f("]/Resources<</Font %d 0 R/XObject<<", LETTERS);
    for (int i = pdf.first; i < end; i++)
        if (kind_of(i) == PICTURE)
            put_f("/I%d %d 0 R", i, i);
    put(">>>>/Annots[");
    for (int i = pdf.first; i < end; i++)
        if (kind_of(i) == LINK)
            put_f("%d 0 R ", i);
    put("]>>\nendobj\n");
}

void pdf_page_ends(int is_there)
{
    draw_into(0);
    if (!is_there)
        return;
    begin_drawing();
    end_string();
    put_shapes(pdf.height);
    put("Q\n");
    if (pdf.pages)
        put_page_number(pdf.pages + 1);
    end_contents();
    put_page();
}

/* ---- the whole file ----------------------------------------------------- */

void pdf_begin(int fd, const char *title)
{
    memset(&pdf, 0, sizeof(pdf));
    pdf.fd = fd;
    reserve(FREE);
    pdf.count = FREE;
    /* Only what a box stands for (ActualText, see pdf_letter) needs 1.5. The
     * second line tells those who carry the file that it isn't a text. */
    put("%PDF-1.5\n%\xE2\xE3\xCF\xD3\n");
    begin_object(INFO, PLAIN);
    put("<</Title<FEFF");
    for (size_t n = strlen(title); n > 0; ) {
        uint32_t c = 0xFFFD;
        int length = max(utf8_get(title, n, &c), 1);
        put_utf16(c);
        title += length;
        n -= (size_t)length;
    }
    put(">>>\nendobj\n");
}

int pdf_works(void)
{
    return !pdf.failed;
}

/* Where each object is, in lines of 20 bytes. */
static void put_table(void)
{
    unsigned start = pdf.size;
    put_f("xref\n0 %d\n0000000000 65535 f \n", pdf.count);
    for (int i = 1; i < pdf.count; i++) {
        unsigned place = pdf.places[i] & ((1u << PLACE_BITS) - 1);
        snprintf(line, sizeof(line), "%u 00000 n \n", FILE_MOST + place);
        line[0] = '0';                  /* so there are ten digits */
        put(line);
    }
    put_f("trailer\n<</Size %d/Root %d 0 R/Info %d 0 R>>\nstartxref\n%u\n"
          "%%%%EOF\n", pdf.count, CATALOG, INFO, start);
}

int pdf_ends(int all)
{
    pdf.failed |= !all;
    if (!pdf.failed) {
        pdf.first = FIRST_NUMBER;
        begin_contents(FIRST_NUMBER);
        if (pdf.pages > 1)
            put_page_number(1);
        end_contents();
        put_fonts();
        begin_object(PAGES, PLAIN);
        put_f("<</Type/Pages/MediaBox[0 0 %d %d]/Count %d/Kids[", SHEET_W,
              SHEET_H, pdf.pages);
        for (int i = FREE; i < pdf.count; i++)
            if (kind_of(i) == PAGE)
                put_f("%d 0 R ", i);
        put("]>>\nendobj\n");
        begin_object(CATALOG, PLAIN);
        put_f("<</Type/Catalog/Pages %d 0 R>>\nendobj\n", PAGES);
    }
    if (!pdf.failed)
        put_table();
    send();
    free(pdf.places);
    free(pdf.shapes.words);
    return !pdf.failed;
}
