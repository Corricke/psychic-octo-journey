#include "page.h"
#include "../picture/picture.h"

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
#define TABLES_MOST   8000
#define OBJECTS_MOST  60000
#define CONTROLS_MOST 500
#define PLACES_MOST   50000
#define ITEMS_MOST    20000
#define FILES_MOST    2000
#define IMAGES_MOST   4000

#define STEP       4096         /* so many bytes of the source at a time */
#define TAG_MOST   16384        /* nothing is looked for further on in a tag,
                                 * nor in what isn't HTML */

#define PARAGRAPH_GAP 7         /* dots */
#define TABLE_GAP     6
#define ROW_GAP       2
#define INDENT        20
#define MARK_GAP      6
#define FRAME_MOST    340       /* of a text in a frame */
#define ARROW_ROOM    34        /* in a list to choose from: for all but the
                                 * text */

/* ---- elements ----------------------------------------------------------- */

enum kind {
    STYLED,                     /* value: a style */
    LINKED,                     /* value: 1 for a part of a picture */
    LABEL, FONT, QUOTED,
    PARAGRAPH, BLOCK,           /* value: the gap around it */
    DIVISION, HEADING, LINE_BREAK, RULE,
    LIST,                       /* value: 1 with numbers */
    ITEM, TERMS, TERM, MEANING, QUOTE, WRITTEN,
    TABLE, ROW, CELL, CAPTION,
    PICTURE, FRAME, META, BASE, FORM, INPUT, SELECT, OPTION, GROUP,
    /* What is in one of these isn't HTML. */
    SKIPPED,                    /* value: 1 for a script */
    TITLE, AREA, PRESSED
};

static const struct tag {
    char name[11];
    unsigned char kind, value;
} tags[] = {
    { "a", LINKED, 0 }, { "area", LINKED, 1 }, { "label", LABEL, 0 },
    { "p", PARAGRAPH, 0 }, { "br", LINE_BREAK, 0 },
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
    { "form", FORM, 0 }, { "input", INPUT, 0 }, { "select", SELECT, 0 },
    { "option", OPTION, 0 }, { "optgroup", GROUP, 0 },
    { "script", SKIPPED, 1 }, { "style", SKIPPED, 0 }, { "svg", SKIPPED, 0 },
    { "template", SKIPPED, 0 }, { "datalist", SKIPPED, 0 },
    { "dialog", SKIPPED, 0 }, { "title", TITLE, 0 }, { "textarea", AREA, 0 },
    { "button", PRESSED, 0 },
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

/* The value of an attribute, for a moment. */
static char value[LINK_SIZE];

/* ---- memory ------------------------------------------------------------- */

/* So large the source can be. */
static int most_of(const struct page *p)
{
    return p->is_picture ? PICTURE_MOST : SOURCE_MOST;
}

/* Room for so many things, of `size` bytes each, and for more to come. There
 * will never be more than `most`: the step to that is a large one, since each
 * takes memory for the old ones and the new ones at the same time. */
static void *room_for(struct page *p, void *things, int *room, int count,
                      int size, int most)
{
    int wanted = max(count, *room + *room / 2 + 16);
    if (wanted > most / 3 * 2)
        wanted = most;
    if (count <= *room || p->failed)
        return things;
    /* A large source whose size nobody knows gets all that it can need: later,
     * there may be no room for a copy of it any more. */
    if (room == &p->room && *room > most_of(p) / 4)
        wanted = most_of(p);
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

/* One more in a list, which is all 0. Returns its number, or -1 if there isn't
 * enough memory, or if there are `most` already. */
static int add_one(struct page *p, void **things, struct list *l, int size,
                   int most)
{
    if (l->count >= most)
        return -1;
    *things = room_for(p, *things, &l->room, l->count + 1, size, most);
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
    p->strings = room_for(p, p->strings, &p->strings_room, at + n, 1,
                          0x7FFFFFFF);
    if (p->failed)
        return 0;
    memcpy(p->strings + at, text, (size_t)n);
    p->strings_size += n;
    return at;
}

/* ---- attributes --------------------------------------------------------- */

/* The text between two places of the source, without spaces around it and only
 * one between words. All letters stay as they are, since it can be an
 * address. */
enum how {
    AS_WORDS,
    TAGGED,                     /* there may be tags in it, which don't count */
    EXACTLY                     /* with all of its spaces */
};
static void text_of(const struct page *p, const char *s, const char *end,
                    enum how how, char *to, int size)
{
    int n = 0, space = 0;
    while (s < end && n < size - 5) {
        unsigned c;
        if (how == TAGGED && *s == '<') {
            while (s < end && *s != '>')
                s++;
            s += s < end;
            continue;
        }
        s += next_letter(s, (int)(end - s), p->windows, &c);
        if (is_blank((int)c) && how != EXACTLY) {
            space = n > 0;
        } else if (c >= ' ') {
            if (space)
                to[n++] = ' ';
            n += utf8_put(c, to + n);
            space = 0;
        }
    }
    to[n] = '\0';
}

/* The same text with what the fonts can show of it, or "" if that is only
 * spaces. It is never longer. */
static char *shown(char *text)
{
    const char *s = text;
    char *to = text;
    uint32_t c;
    int any = 0;
    while (*s) {
        s += utf8_get(s, 4, &c);
        if ((c = plain_letter(c)))
            to += utf8_put(c, to);
        any |= is_seen_letter(c);
    }
    *(any ? to : text) = '\0';
    return text;
}

/* The attributes of a tag. */
struct attributes {
    const char *from, *to;
};

/* Where the value of one is, or nothing if it has none. 0 if it isn't
 * there. */
static int find_attribute(const struct attributes *a, const char *name,
                          struct attributes *v)
{
    const char *s = a->from, *end = a->to;
    v->from = v->to = s;
    while (s < end) {
        const char *from = s;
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
            if (same)
                *v = (struct attributes){ from, s };
            s += quote && s < end;
        } else if (s == behind && s < end) {
            s++;                                /* a / */
        }
        if (same)
            return 1;
    }
    return 0;
}

/* The value, which is "" if there is none. 0 if the attribute isn't there. */
static int attribute(const struct page *p, const struct attributes *a,
                     const char *name, char *value, int size)
{
    struct attributes v;
    int there = find_attribute(a, name, &v);
    text_of(p, v.from, v.to, AS_WORDS, value, size);
    return there;
}

static int is_attribute(const struct page *p, const struct attributes *a,
                        const char *name, const char *value)
{
    char text[32];
    return attribute(p, a, name, text, sizeof(text)) && same_name(text, value);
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
    return same_name(text, "center") || same_name(text, "middle")
           ? CENTRED : NOT_CENTRED;
}

/* ---- writing the contents ----------------------------------------------- */

/* Is there room for so many bytes more? */
static int more(struct page *p, int n)
{
    int used = p->length & (PIECE_SIZE - 1), i = p->length >> PIECE_BITS;
    if (p->contents[i] && used + n <= PIECE_SIZE)
        return 1;
    if (p->contents[i]) {
        memset(p->contents[i] + used, C_NOTHING, (size_t)(PIECE_SIZE - used));
        p->length += PIECE_SIZE - used;
        i++;
    }
    p->full |= i >= PIECES - 1;         /* the last one is for a last line */
    if (i >= PIECES || !(p->contents[i] = malloc(PIECE_SIZE)))
        p->failed = 1;
    return !p->failed;
}

static void put_code(struct page *p, enum code code, const int data[])
{
    int n = code_length[code];
    if (!more(p, 1 + n))
        return;
    unsigned char *to = contents_at(p, p->length);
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
    p->length += utf8_put(c, (char *)contents_at(p, p->length));
    p->filled |= is_seen_letter(c);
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
    p->now_left = left;
    p->now_right = p->right;
    p->now_align = align;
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
            nothing_waits(p);
        } else {
            put_block(p, 1 + blank, p->gap, p->left, align);
        }
    }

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
        p->mark[0] = '\0';
    }
    if (p->space) {
        /* It only has what the words on both sides have: a link isn't
         * underlined further than its words. */
        set_style(p, p->now_style & p->style,
                  p->link == p->now_link ? p->link : 0);
        put_letter(p, ' ');
        p->space = 0;
    }
    set_style(p, p->style, p->link);
}

/* A letter in a list to choose from. */
static void add_to_option(struct page *p, unsigned c)
{
    int n = p->option_length;
    if (n < 0 || c < ' ')
        c = ' ';
    if (n < 0 || n > (int)sizeof(p->option) - 6 ||
        (c == ' ' && (n == 0 || p->option[n - 1] == ' ')))
        return;
    p->option_length += utf8_put(c, p->option + n);
}

/* A letter of the text of the page. */
static void add_letter(struct page *p, unsigned c)
{
    const struct table *t = table_now(p);
    int after = p->after_return;
    if (p->picking >= 0) {
        add_to_option(p, c);
        return;
    }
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

/* What comes next doesn't touch what is there. */
static void keep_apart(struct page *p)
{
    if (!(p->style & EXACT))
        p->space = 1;
}

/* A thing in the line. Returns its number, or -1. */
static int put_object(struct page *p, int control, int image, const char *text,
                      int wide)
{
    void *objects = p->objects;
    int i = add_one(p, &objects, &p->object_list, sizeof(*p->objects),
                    OBJECTS_MOST);
    p->objects = objects;
    if (i < 0)
        return -1;
    begin(p);
    struct object *o = &p->objects[i];
    o->control = (short)control;
    o->image = (short)image;
    o->text = keep(p, text);
    o->wide = (short)wide;
    if (control >= 0 && more(p, 1 + code_length[C_OBJECT]))
        p->controls[control].at = p->length;
    PUT(p, C_OBJECT, i, i >> 8);
    p->filled = 1;
    return i;
}

/* A control has a space on both sides, as a word: a frame that touches its
 * neighbours would look like a part of them. */
static void add_control(struct page *p, int control, const char *text,
                        int wide)
{
    keep_apart(p);
    put_object(p, control, -1, text, wide);
    keep_apart(p);
}

/* So wide is a frame with a text in it. Without one it only says that a picture
 * is coming. */
static int frame_width(const char *text)
{
    return *text ? min(text_width(SMALL, text) + 8, FRAME_MOST) : 14;
}

static void name_object(struct page *p, int i, const char *text)
{
    p->objects[i].text = keep(p, text);
    p->objects[i].wide = (short)frame_width(text);
}

/* ---- open elements ------------------------------------------------------ */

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
        if (kind_of(p, i) == LINKED || kind_of(p, i) == LABEL) {
            p->link = o->number ? o->number : p->link;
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
        /* One across several columns may be the last one of its row. */
        if (t->is_tall && t->column != NO_COLUMN)
            t->tall = (unsigned char)min(t->tall, t->column + t->span - 1);
        if (t->cell >= 0)               /* page.c sees whether it is LONG */
            *contents_at(p, t->cell) = (unsigned char)(
                (t->is_tall ? TALL : 0) | (t->span == 1 ? 0 : ACROSS));
        nothing_waits(p);
    }
    t->column = NO_COLUMN;
    t->begun = t->is_tall = 0;
}

/* The element at this place ends. */
static void leave(struct page *p, int i)
{
    enum kind kind = kind_of(p, i);
    if (kind == LINKED) {
        if (p->bare && p->bare_end == p->length)
            name_object(p, p->bare - 1, "picture");
        p->bare = 0;
    }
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

/* A tag that begins a new block. If a heading has no end, it ends here, and so
 * do the words for a box. */
static void block_tag(struct page *p, int gap)
{
    int i = nearest(p, HEADING, -1);
    if (i >= 0 && p->open[i].start < p->length)
        end_heading(p, i);
    i = nearest(p, LABEL, -1);
    if (i >= 0 && p->open[i].start < p->length)
        leave(p, i);
    new_block(p, gap);
}

/* ---- links and names ---------------------------------------------------- */

/* The number of a new one, + 1, or 0. `to` is as in `links`. */
static int new_link(struct page *p, int to)
{
    void *links = p->links;
    int i = add_one(p, &links, &p->link_list, sizeof(*p->links), 0xFFFFFF);
    p->links = links;
    if (i >= 0)
        p->links[i] = to;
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
    p->link = new_link(p, keep(p, address));
    add_text(p, text);
    p->style = style;
    p->link = link;
    new_block(p, PARAGRAPH_GAP);
}

/* ---- pictures ----------------------------------------------------------- */

/* What there is to read of a picture, or of a button that is a link. If that is
 * nothing, and there is nothing else in the link either, it gets a name when
 * that ends. */
static void add_description(struct page *p, int image, char *text)
{
    int link = nearest(p, LINKED, -1);
    int first = link >= 0 && p->open[link].start == p->length;
    int bare = first || (p->bare && p->bare_end == p->length);
    if (!*shown(text) && image < 0 && link < 0)
        return;
    int i = put_object(p, -1, image, text, frame_width(text));
    if (i < 0 || *text || !bare)
        p->bare = 0;
    else if (first)
        p->bare = i + 1;
    p->bare_end = p->length;
}

/* What a page says about the size of a picture: dots, or as something less than
 * 0 hundredths of the room for it. 0 if it says nothing. */
static int size_of(const struct page *p, const struct attributes *a,
                   const char *name)
{
    char text[16];
    int n = min(number_of(p, a, name, 0), 30000);
    attribute(p, a, name, text, sizeof(text));
    return strchr(text, '%') ? -min(n, 100) : n;
}

/* Of a picture in several sizes, "a.jpg 400w, b.jpg 1600w", take the smallest
 * one that is large enough, or the largest. 0 if they aren't told by their
 * width, as in "a.jpg, b.jpg 2x"; then it is the first one. */
static int best_of_set(const struct attributes *v, int wide,
                       struct attributes *best)
{
    int most = 0;
    *best = (struct attributes){ v->from, v->from };
    for (const char *s = v->from; s < v->to; ) {
        while (s < v->to && (is_blank(*s) || *s == ','))
            s++;
        const char *from = s;
        while (s < v->to && !is_blank(*s))
            s++;
        const char *end = s;
        int w = 0;
        while (end > from && end[-1] == ',')
            end--;
        if (end == s) {
            while (s < v->to && is_blank(*s))
                s++;
            for (; s < v->to && is_digit(*s) && w < 100000; s++)
                w = 10 * w + *s - '0';
            w = s < v->to && *s == 'w' ? w : 0;
            while (s < v->to && *s != ',')
                s++;
        }
        if (end > from && (best->from == best->to ||
                           (w && (w < most ? w >= wide : most < wide)))) {
            *best = (struct attributes){ from, end };
            most = w;
        }
    }
    return most;
}

/* Where a picture is, in `value`, or "". Returns 1 if the page has only told a
 * script. */
static int find_picture(const struct page *p, const struct attributes *a,
                        int wide)
{
    static const char *const names[] = {
        "data-src", "data-lazy-src", "data-original"
    };
    struct attributes v, best;
    int lazy = 0;
    attribute(p, a, "src", value, sizeof(value));
    if (starts(value, "data:"))         /* it only keeps the place */
        value[0] = '\0';
    if (find_attribute(a, "srcset", &v) &&
        (best_of_set(&v, wide, &best) || !*value) && best.to > best.from)
        text_of(p, best.from, best.to, AS_WORDS, value, sizeof(value));
    for (int i = 0; i < 3 && !*value; i++)
        lazy = attribute(p, a, names[i], value, sizeof(value));
    return lazy;
}

/* The number of the file with this address, or -1. */
static int add_file(struct page *p, const char *address)
{
    void *files = p->files;
    unsigned sum = 0;
    for (const char *s = address; *s; s++)
        sum = sum * 31 + (unsigned char)*s;
    for (int i = 0; i < p->file_list.count; i++)
        if (p->files[i].sum == sum &&
            strcmp(p->strings + p->files[i].address, address) == 0)
            return i;
    int i = add_one(p, &files, &p->file_list, sizeof(*p->files), FILES_MOST);
    p->files = files;
    if (i >= 0) {
        p->files[i].sum = sum;
        p->files[i].address = keep(p, address);
    }
    return i;
}

/* The same for a picture. */
static int add_image(struct page *p, const struct image *new)
{
    void *images = p->images;
    for (int i = 0; i < p->image_list.count; i++) {
        const struct image *m = &p->images[i];
        if (m->file == new->file && m->want_w == new->want_w &&
            m->want_h == new->want_h && m->around == new->around)
            return i;
    }
    int i = add_one(p, &images, &p->image_list, sizeof(*p->images),
                    IMAGES_MOST);
    p->images = images;
    if (i >= 0) {
        p->images[i] = *new;
        fit_image(p, &p->images[i], p->making);
    }
    return i;
}

static void add_picture(struct page *p, const struct attributes *a)
{
    /* The lists that servers make of their files have columns behind it. */
    int exact = p->style & EXACT && !p->link, image = -1;
    static char text[LINK_SIZE];
    struct image m;
    struct attributes v;
    find_attribute(a, "alt", &v);
    text_of(p, v.from, v.to, exact ? EXACTLY : AS_WORDS, text, sizeof(text));
    if (exact && *text) {
        add_text(p, text);
        return;
    }
    memset(&m, 0, sizeof(m));
    m.want_w = (short)size_of(p, a, "width");
    m.want_h = (short)max(size_of(p, a, "height"), 0);
    /* Nobody would see that: such pictures count who has been here. */
    int w = number_of(p, a, "width", 9), h = number_of(p, a, "height", 9);
    if (!w || !h || (w <= 2 && h <= 2))
        return;
    int around = is_link(p, p->link) ? 2 : 0;   /* its frame */
    for (int i = 0; i < p->depth; i++)
        around += p->open[i].left + p->open[i].right;
    m.around = (short)min(around, 300);
    int lazy = find_picture(p, a, m.want_w > 0 ? m.want_w
                                               : widest_image(p, m.around));
    int before = p->lazy;
    p->lazy = 0;
    if (*value && (m.file = add_file(p, value)) >= 0)
        image = add_image(p, &m);
    /* It can be there once more, for those who have no scripts. */
    if (before && !lazy && image >= 0 &&
        p->images[before - 1].file == m.file)
        return;
    p->lazy = lazy ? image + 1 : 0;
    add_description(p, image, text);
}

/* The page is only a picture. */
static void show_file(struct page *p)
{
    struct image m;
    memset(&m, 0, sizeof(m));
    m.file = add_file(p, "");
    if (m.file < 0)
        return;
    struct file *f = &p->files[m.file];
    f->bytes = p->source;
    f->size = p->size;
    f->lost = picture_size(p->source, p->size, &f->w, &f->h) <= 0;
    put_object(p, -1, add_image(p, &m), "", frame_width(""));
}

/* ---- tables ------------------------------------------------------------- */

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

/* ---- forms -------------------------------------------------------------- */

static void begin_form(struct page *p, const struct attributes *a)
{
    void *forms = p->forms;
    int i = add_one(p, &forms, &p->form_list, sizeof(*p->forms),
                    CONTROLS_MOST);
    p->forms = forms;
    p->form = i;
    new_block(p, 0);
    if (i < 0)
        return;
    attribute(p, a, "action", value, sizeof(value));
    p->forms[i].action = keep(p, value);
    p->forms[i].post = is_attribute(p, a, "method", "post");
}

/* A new one with this value, or -1. */
static int new_control(struct page *p, int kind, const struct attributes *a,
                       const char *text)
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
    c->at = -1;
    if (!html_type(p, i, text))
        p->failed = 1;
    return i;
}

/* Without a form, only a script would know what it is for. */
static void add_button(struct page *p, const struct attributes *a,
                       char *label)
{
    int i = p->form < 0 ? -1 : new_control(p, BUTTON, a, value);
    const char *text = *shown(label) ? label : "Submit";
    if (i >= 0)
        add_control(p, i, text, min(text_width(SYSTEM, text) + 20,
                                    FRAME_MOST));
}

static void add_field(struct page *p, const struct attributes *a, int letters)
{
    char hint[80];
    int i = new_control(p, FIELD, a, value);
    attribute(p, a, "placeholder", hint, sizeof(hint));
    if (i >= 0)
        add_control(p, i, shown(hint), 6 * limit(letters, 3, 38) + 10);
}

/* What comes now in this element are the words for the last box: a click on
 * them ticks it, too. */
static void begin_label(struct page *p, int i)
{
    p->open[i].number = new_link(p, ~p->box);
    look_at_open(p);
}

static void add_input(struct page *p, const struct attributes *a)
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
    char type[16], no[2];
    int kind = FIELD, i, label;
    attribute(p, a, "type", type, sizeof(type));
    for (unsigned k = 0; k < sizeof(types) / sizeof(types[0]); k++)
        if (same_name(type, types[k].type))
            kind = types[k].kind;
    if (kind < 0)
        return;
    /* It would be in the address, for everybody to read. */
    if (same_name(type, "password") && p->form >= 0)
        p->forms[p->form].post = 1;
    int has_value = attribute(p, a, "value", value, sizeof(value));
    switch (kind) {
    case BUTTON:
        if (!has_value)
            attribute(p, a, "alt", value, sizeof(value));
        add_button(p, a, value);
        break;
    case FIELD:
        add_field(p, a, number_of(p, a, "size", 20));
        break;
    case HIDDEN:
        new_control(p, kind, a, value);
        break;
    default:
        i = new_control(p, kind, a, has_value ? value : "on");
        if (i < 0)
            break;
        p->controls[i].on = attribute(p, a, "checked", no, sizeof(no));
        attribute(p, a, "id", value, sizeof(value));
        p->box = i;
        p->box_id = keep(p, value);
        if ((label = nearest(p, LABEL, -1)) >= 0)
            begin_label(p, label);
        add_control(p, i, "", 11);
    }
}

/* ---- lists to choose from ----------------------------------------------- */

/* The text of the last item is there. */
static void end_option(struct page *p)
{
    static char label[sizeof(p->option)];
    int n = p->option_length;
    if (n < 0 || p->failed)
        return;
    struct item *item = &p->items[p->item_list.count - 1];
    if (n > 0 && p->option[n - 1] == ' ')
        n--;
    p->option[n] = '\0';
    p->option_length = -1;
    int text = keep(p, p->option);
    if (item->value < 0)
        item->value = text;
    if (!item->label) {
        memcpy(label, p->option, (size_t)n + 1);
        shown(label);
        item->label = strcmp(label, p->option) == 0 ? text : keep(p, label);
    }
    if (!p->failed)
        p->pick_wide = max(p->pick_wide,
                           text_width(SYSTEM, p->strings + item->label));
}

/* An item, or the name of a group of them. */
static void begin_option(struct page *p, const struct attributes *a, int state)
{
    char no[2];
    void *items = p->items;
    int grey = attribute(p, a, "disabled", no, sizeof(no)) ? ITEM_GREY : 0;
    end_option(p);
    if (state & ITEM_TITLE)
        p->group = grey;
    attribute(p, a, "label", value, sizeof(p->option));
    int label = keep(p, shown(value));
    int i = p->picking < 0 ? -1
            : add_one(p, &items, &p->item_list, sizeof(*p->items), ITEMS_MOST);
    p->items = items;
    if (i < 0)
        return;
    struct item *item = &p->items[i];
    item->label = label;
    item->value = -1;
    item->state = state | grey | p->group;
    p->pick_wide = max(p->pick_wide, text_width(SYSTEM, p->strings + label));
    if (state & ITEM_TITLE)
        return;
    if (attribute(p, a, "selected", no, sizeof(no)))
        item->state |= ITEM_ON;
    if (attribute(p, a, "value", value, sizeof(value)))
        item->value = keep(p, value);
    p->option_length = 0;
}

static void end_select(struct page *p)
{
    int control = p->picking, chosen = -1, first = -1;
    if (control < 0)
        return;
    end_option(p);
    p->picking = -1;
    struct control *c = &p->controls[control];
    c->items = p->item_list.count - c->first;
    if (!c->items || p->failed)
        return;
    /* Only the last one that says so is chosen, and if none does, the first one
     * that can be. But if the page wants to show several lines of it, there
     * can be none. */
    for (int i = c->first; i < c->first + c->items && !c->many; i++) {
        struct item *item = &p->items[i];
        if (first < 0 && !(item->state & (ITEM_GREY | ITEM_TITLE)))
            first = i;
        if (item->state & ITEM_ON)
            chosen = i;
        item->state &= ~ITEM_ON;
    }
    if (chosen < 0 && !c->on)
        chosen = first;
    if (chosen >= 0)
        p->items[chosen].state |= ITEM_ON;
    if (c->many || chosen < 0)
        p->pick_wide = max(p->pick_wide, text_width(SYSTEM, NONE_CHOSEN));
    add_control(p, control, "", min(p->pick_wide, 460) + ARROW_ROOM);
}

static void begin_select(struct page *p, const struct attributes *a)
{
    char no[2];
    int i = new_control(p, PICK, a, "");
    if (i < 0)
        return;
    struct control *c = &p->controls[i];
    c->first = p->item_list.count;
    c->many = attribute(p, a, "multiple", no, sizeof(no));
    c->grey = attribute(p, a, "disabled", no, sizeof(no));
    c->on = number_of(p, a, "size", 1) > 1;     /* see end_select */
    p->picking = i;
    p->pick_wide = 14;                  /* two digits */
    p->option_length = -1;
    p->group = 0;
}

/* A tag in such a list. If it can't be in there, the end of the list is
 * missing, and that is here. Returns 0 for that, and for what is to be left out
 * in the same way as elsewhere. */
static int tag_in_select(struct page *p, int tag, int ends,
                         const struct attributes *a)
{
    enum kind kind = tag < 0 ? STYLED : tags[tag].kind;
    if (kind == OPTION && !ends)
        begin_option(p, a, 0);
    else if (kind == OPTION)
        end_option(p);
    else if (kind == GROUP && !ends)
        begin_option(p, a, ITEM_TITLE);
    else if (kind == GROUP)
        p->group = 0;
    else if (kind != STYLED && kind != FONT && kind != LINE_BREAK &&
             kind != RULE && kind != PICTURE && kind != SKIPPED)
        end_select(p);
    return p->picking >= 0 && kind != SKIPPED;
}

/* ---- tags --------------------------------------------------------------- */

/* Returns 0 if it leads nowhere. */
static int begin_link(struct page *p, int tag, const struct attributes *a)
{
    int i = nearest(p, LINKED, -1);
    if (attribute(p, a, "name", value, sizeof(value)))
        add_name(p, value);
    if (!attribute(p, a, "href", value, sizeof(value)))
        return 0;
    if (i >= 0)                         /* one can't be in another */
        leave(p, i);
    if (starts(value, "javascript:"))   /* it would do nothing */
        return 0;
    if (is_link(p, p->now_link))
        keep_apart(p);                  /* on the web, a style sheet does */
    struct open *o = enter(p, tag);
    if (o)
        o->number = new_link(p, keep(p, value));
    p->bare = 0;
    look_at_open(p);
    return o != 0;
}

/* A part of a picture that leads somewhere. As that can't be seen, it is a link
 * of its own. */
static void add_area(struct page *p, int tag, const struct attributes *a)
{
    char name[80];
    if (!attribute(p, a, "alt", name, sizeof(name)) || !*shown(name))
        attribute(p, a, "href", name, sizeof(name));
    keep_apart(p);
    if (begin_link(p, tag, a)) {
        add_text(p, name);
        leave(p, p->depth - 1);
    }
    keep_apart(p);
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
        if (t->value)
            add_area(p, tag, a);
        else
            begin_link(p, tag, a);
        return;
    case LABEL:
        if ((i = nearest(p, LABEL, -1)) >= 0)
            leave(p, i);
        if (enter(p, tag) && p->box_id &&
            attribute(p, a, "for", value, sizeof(value)) &&
            strcmp(value, p->strings + p->box_id) == 0)
            begin_label(p, p->depth - 1);
        break;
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
        begin_form(p, a);
        return;
    case INPUT:
        add_input(p, a);
        return;
    case SELECT:
        begin_select(p, a);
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
    case LABEL:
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

/* ---- the source --------------------------------------------------------- */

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
    const char *from = p->source + p->start;
    const char *to = p->source + min(p->read, p->start + TAG_MOST);
    const struct attributes a = {
        p->source + p->tag, p->source + min(p->start - 1, p->tag + TAG_MOST)
    };
    char type[16], label[64];
    switch (tags[p->inside].kind) {
    case TITLE:
        text_of(p, from, to, AS_WORDS, value, 256);
        if (!p->title)
            p->title = keep(p, shown(value));
        break;
    case AREA:
        text_of(p, from, to, AS_WORDS, value, sizeof(value));
        add_field(p, &a, number_of(p, &a, "cols", 38));
        break;
    case PRESSED:
        text_of(p, from, to, TAGGED, label, sizeof(label));
        if (is_link(p, p->link)) {
            add_description(p, -1, label);
            break;
        }
        if (attribute(p, &a, "type", type, sizeof(type)) &&
            !same_name(type, "submit"))
            break;
        /* Its text needn't be what it sends. */
        attribute(p, &a, "value", value, sizeof(value));
        add_button(p, &a, label);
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

/* The source has ended, but that element hasn't: somebody has forgotten it, as
 * in "<title>My Cats". Then only the rest of its line is in it, up to the next
 * tag, and what is behind that is read again. This is done only once, as
 * there can be thousands of them. Returns 0 if there is nothing to do. */
static int end_inside(struct page *p)
{
    if (p->inside < 0 || tags[p->inside].kind == SKIPPED || p->endless)
        return 0;
    p->endless = 1;
    p->read = p->start;
    while (p->read < min(p->size, p->start + TAG_MOST) &&
           !strchr("<\r\n", p->source[p->read]))
        p->read++;
    read_inside(p);
    p->inside = -1;
    return 1;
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
    if (p->picking >= 0 && tag_in_select(p, tag, ends, &a))
        return 1;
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
        p->scripts |= tags[tag].value;
        p->tag = (int)(behind - p->source);
        p->start = p->read;
        return 1;
    }
    start_tag(p, tag, &a);
    return 1;
}

/* What isn't all there says so at its end, and nothing at all isn't left
 * white. */
static void add_end(struct page *p)
{
    const char *text =
        p->missing ? p->strings + p->missing :
        p->cut || p->full ? "The rest of this page isn't shown." :
        p->filled ? "" :
        p->scripts ? "There is no text in this page. It is made by scripts, "
                     "which Web doesn't have."
                   : "There is no text in this page.";
    new_block(p, 2 * PARAGRAPH_GAP);
    add_text(p, text);
}

/* All of it is read. */
static void finish(struct page *p)
{
    if (p->is_picture)
        show_file(p);
    end_select(p);
    leave_to(p, 0);
    nothing_waits(p);
    p->mark[0] = '\0';
    add_end(p);
    p->done = 1;
    start_lines(p);
}

void cut_contents(struct page *p, const struct line *l)
{
    for (int i = (l->at >> PIECE_BITS) + 1; i < PIECES; i++) {
        free(p->contents[i]);
        p->contents[i] = 0;
    }
    p->length = l->at;
    p->now_style = l->style;
    p->now_link = (int)l->link;
    p->full = 1;
    if (p->table_list.count)            /* no other one is around this one */
        PUT(p, C_END_TABLE, 0, 0);
    add_end(p);
}

/* Read a little. Returns 0 if more of the source is needed for that. */
static int read_some(struct page *p)
{
    int left = STEP, more = 1;
    if (p->is_picture)
        p->read = p->size;
    while (left > 0 && more && !p->failed) {
        if (p->read == p->size || p->full) {
            if (p->ended && !p->full && end_inside(p))
                continue;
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
            if (!(*s & 0x80) && (*s != '&' || p->plain)) {
                c = (unsigned char)*s;
                n = 1;
            } else {
                n = next_letter(s, n, p->windows, &c);
                left -= 16;             /* a name takes time */
            }
            add_letter(p, c);
            p->read += n;
            left -= n;
        }
    }
    return more;
}

/* ---- what others call --------------------------------------------------- */

struct page *html_new(enum source kind)
{
    struct page *p = malloc(sizeof(*p));
    if (!p)
        return 0;
    memset(p, 0, sizeof(*p));
    p->plain = kind == SOURCE_TEXT;
    p->is_picture = kind == SOURCE_PICTURE;
    p->inside = p->form = p->picking = -1;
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
    for (int i = 0; i < p->file_list.count && !p->is_picture; i++)
        free(p->files[i].bytes);
    for (int i = 0; i < p->image_list.count; i++)
        free(p->images[i].dots.words);
    free(p->source);
    for (int i = 0; i < PIECES; i++)
        free(p->contents[i]);
    free(p->strings);
    free(p->links);
    free(p->places);
    free(p->objects);
    free(p->tables);
    free(p->controls);
    free(p->forms);
    free(p->items);
    free(p->files);
    free(p->images);
    for (int i = 0; i < SETS; i++)
        free_lines(p, i);
    free(p);
}

/* All but these are UTF-8, or the fonts have nothing of them. */
void html_charset(struct page *p, const char *name)
{
    static const char *const known[] = { "8859-1", "1252", "latin1" };
    p->looked = *name != 0;
    p->windows = 0;
    for (; *name; name++)
        for (int i = 0; i < 3; i++)
            p->windows |= starts(name, known[i]) != 0;
}

void html_size(struct page *p, unsigned size)
{
    int most = most_of(p);
    most = size < (unsigned)most ? (int)size : most;
    if (!p->source && most && (p->source = malloc((size_t)most)))
        p->room = most;
}

int html_add(struct page *p, const char *bytes, int n)
{
    if (n > most_of(p) - p->size) {
        n = most_of(p) - p->size;
        p->cut = 1;
    }
    if (n > 0 && !p->ended)
        p->source = room_for(p, p->source, &p->room, p->size + n, 1,
                             most_of(p));
    if (n > 0 && !p->ended && !p->failed) {
        memcpy(p->source + p->size, bytes, (size_t)n);
        p->size += n;
    }
    return !p->cut;
}

void html_end(struct page *p, const char *missing)
{
    /* If somebody has said that it is much more, all that memory is given
     * back. */
    char *less = p->size < p->room / 2 ? malloc((size_t)p->size + 1) : 0;
    if (less) {
        memcpy(less, p->source, (size_t)p->size);
        free(p->source);
        p->source = less;
        p->room = p->size;
    }
    p->ended = 1;
    if (missing)
        p->missing = keep(p, missing);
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

int html_is_whole(const struct page *p)
{
    return p->ended && !p->cut && !p->missing;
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

const char *html_image(const struct page *p, int image)
{
    return p->strings + p->files[p->images[image].file].address;
}

/* ---- forms -------------------------------------------------------------- */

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
            strcmp(p->strings + other->name, p->strings + c->name) == 0)
            other->on = 0;
    }
    c->on = 1;
}

const char *html_item(const struct page *p, int control, int i, int *state)
{
    const struct item *item = &p->items[p->controls[control].first + i];
    *state = item->state;
    return p->strings + item->label;
}

void html_pick(struct page *p, int control, int i)
{
    const struct control *c = &p->controls[control];
    struct item *items = p->items + c->first;
    for (int k = 0; k < c->items && !c->many; k++)
        items[k].state &= ~ITEM_ON;
    items[i].state ^= ITEM_ON;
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
        if (c->form != form || c->grey)
            continue;
        if (c->kind == BUTTON && button < 0)
            button = i;                 /* Enter is for the first one */
        if (!*name || (c->kind == BUTTON && i != button) ||
            ((c->kind == BOX || c->kind == CHOICE) && !c->on))
            continue;
        /* A list can send any number of its items, all others one text. */
        for (int k = 0; k < (c->kind == PICK ? c->items : 1); k++) {
            const char *text = c->value;
            if (c->kind == PICK) {
                const struct item *item = &p->items[c->first + k];
                if ((item->state & (ITEM_ON | ITEM_GREY)) != ITEM_ON)
                    continue;
                text = p->strings + item->value;
            }
            if (!add_coded(to, &n, before, name) ||
                !add_coded(to, &n, '=', text))
                return 0;
            before = '&';
        }
    }
    return 1;
}
