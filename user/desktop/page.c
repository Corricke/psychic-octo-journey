#include "art.h"
#include "find.h"
#include "page.h"
#include "../picture/picture.h"

/*
 * Showing a page: from its contents to lines as wide as a window, and from
 * there to the screen. See page.h.
 */

#define MARGIN     10           /* at both sides */
#define TOP        8
#define BOTTOM     10
#define STEP       1500         /* so many letters at a time */
#define LINE_MOST  3000         /* bytes in a line: a page can have any number
                                 * of things that can't be seen, and whoever
                                 * looks at a line goes past all of them */
#define CELL_GAP   14           /* between two cells. If need be it is less, */
#define LEAST_GAP  5            /* for columns that are below each other */
#define TALL_GAP   7            /* where the cells of a row are below each */
#define ROW_GAP    10           /* other; and between such rows */
#define BESIDE     40           /* a text isn't beside what is taller */
#define LAST_CELL  130          /* so much is enough for the last column: it
                                 * can have several lines */
#define WIDER      6            /* a text with 80 columns fits into the largest
                                 * window if its right margin is less */
#define NARROW     70           /* no indent makes a line shorter than that */
#define TOUCH_GAP  4            /* as wide as a space */
#define PARAGRAPH  5            /* a gap as large as this is an empty line in
                                 * the text that is copied */

/* What a font takes above the foot of its letters and below it, with some room
 * between the lines; and which row of a letter is its foot. */
static const struct {
    unsigned char above, below, foot;
} fonts[FONTS] = {
    [SYSTEM] = { 13, 4, 12 }, [SMALL] = { 10, 3, 9 }, [TERMINAL] = { 9, 3, 8 },
};

static const struct {
    unsigned char above, below;
} controls[] = {
    [FIELD] = { 12, 6 }, [BUTTON] = { 14, 6 }, [BOX] = { 9, 3 },
    [CHOICE] = { 9, 3 }, [PICK] = { 14, 7 }, [HIDDEN] = { 0, 0 },
}, text_frame = { 11, 5 };
#define APART  2                /* a picture begins so far below what hangs down
                                 * from the line above it */

/* ---- letters and things ------------------------------------------------- */

static int style_font(int style)
{
    return style & CODE ? TERMINAL : style & BIG ? SYSTEM : SMALL;
}

/* With the free dot at its right. */
static int letter_width(int style, unsigned c)
{
    int font = style_font(style);
    return char_width(font, c) + (style & THICK && font != TERMINAL);
}

static int number(const unsigned char *data)
{
    return data[0] | data[1] << 8;
}

static const struct image *image_of(const struct page *p,
                                    const struct object *o)
{
    return o->image < 0 ? 0 : &p->images[o->image];
}

int widest_image(const struct page *p, int around)
{
    return max(p->width - 2 * MARGIN - around, NARROW);
}

void fit_image(struct page *p, struct image *m, int set)
{
    const struct file *f = &p->files[m->file];
    int widest = widest_image(p, m->around);
    int w = f->w, h = f->h, want_w = m->want_w;
    int why = f->nothing ? NOTHING : f->lost ? LOST : COMES;
    if (want_w < 0)
        want_w = max(-want_w * widest / 100, 1);
    if (!w && want_w && m->want_h)
        w = h = 1;                      /* the page knows all about it */
    if (why != COMES)
        w = 0;
    if (w) {
        picture_fit(&w, &h, want_w, m->want_h, widest);
        if (h > TALLEST)
            picture_fit(&w, &h, 0, TALLEST, widest);
        if (w <= 2 && h <= 2) {         /* nobody would see that */
            why = NOTHING;
            w = 0;
        }
    }
    m->box[set].w = (short)w;
    m->box[set].h = (short)(w ? h : why);
}

/* How much room a thing has in its line, in this set of lines. */
struct extent {
    int w, above, below;
    int framed;                 /* it is only a frame with a text */
};
static void measure(const struct page *p, const struct object *o, int linked,
                    int set, struct extent *e)
{
    const struct image *m = image_of(p, o);
    int most = p->width - 2 * MARGIN;
    *e = (struct extent){ min(o->wide, most), text_frame.above,
                          text_frame.below, 0 };
    if (o->control >= 0) {
        e->above = controls[p->controls[o->control].kind].above;
        e->below = controls[p->controls[o->control].kind].below;
    } else if (m && m->box[set].w) {    /* a link has a line around it */
        e->w = m->box[set].w + 2 * linked;
        e->above = m->box[set].h + 2 * linked;
        e->below = 0;
    } else {
        int why = m ? m->box[set].h : LOST;
        e->framed = why == COMES || (why == LOST && p->strings[o->text]);
        if (!e->framed)
            e->w = e->above = e->below = 0;
    }
}

/* Where a column begins, from the left of its table. */
static int column_x(const struct table *t, int set, int column)
{
    int x = 0;
    for (int i = 0; i < column && i < COLUMNS; i++)
        if (t->in[set].wide[i])
            x += t->in[set].wide[i] + t->in[set].gap;
    return x;
}

/* Where a cell is that isn't the first thing in its line. With `fresh` it is
 * the first one in another cell. */
static int cell_x(const struct table *t, int set, int column, int x, int fresh)
{
    x += fresh ? 0 : t->in[set].gap;
    return t->in[set].aligned && column != NO_COLUMN
           ? max(x, t->in[set].left + column_x(t, set, column)) : x;
}

/* What a cursor has come past. */
struct piece {
    int code;                   /* or 0 for a letter */
    const unsigned char *data;  /* what is behind the code */
    unsigned c;                 /* or the letter */
    int x, w;
    struct extent room;         /* only of a thing */
};

/* Come past the next letter or code. Where the first thing of a line is, the
 * codes before it say: that is only for who makes the lines. */
static void next_piece(const struct page *p, int set, struct cursor *c,
                       struct piece *got)
{
    const unsigned char *s = contents_at(p, c->at);
    int touch = NOTHING_THERE;
    got->code = *s < ' ' ? *s : 0;
    got->data = s + 1;
    got->w = 0;
    if (!got->code) {
        uint32_t letter = 0;
        c->at += utf8_get((const char *)s, 4, &letter);
        got->c = letter;
        got->w = letter_width(c->style, letter);
        touch = letter == ' ' ? A_SPACE : A_LETTER;
        /* What is between two spaces, or before one, can be a picture that
         * isn't to be seen. Then it isn't either. */
        if (letter == ' ' && !(c->style & EXACT) &&
            (!c->begun || c->touch == A_SPACE)) {
            got->w = 0;
            return;
        }
    } else {
        c->at += 1 + code_length[got->code];
    }
    switch (got->code) {
    case C_STYLE:
        c->style = s[1];
        break;
    case C_LINK:
        c->link = s[1] | s[2] << 8 | s[3] << 16;
        break;
    case C_OBJECT:
        measure(p, &p->objects[number(s + 1)], is_link(p, c->link), set,
                &got->room);
        got->w = got->room.w;
        touch = !got->w ? NOTHING_THERE : got->room.framed ? A_FRAME
                                                           : A_PICTURE;
        break;
    case C_RULE:
        got->w = max(p->width - MARGIN - c->x, 1);
        got->room = (struct extent){ got->w, 1, 1, 0 };
        break;
    case C_CELL:
        if (c->begun)
            c->x = cell_x(&p->tables[number(s + 1)], set, s[3], c->x,
                          c->fresh);
        c->fresh = c->begun;
        break;
    case C_BLOCK:                       /* at the beginning of a cell */
        if (c->begun)
            c->x += s[3];
        c->indent = s[3];
        break;
    case C_MARK:
        if (c->begun)
            c->x -= min(s[1], c->indent);
        break;
    case C_SPACE:
        c->x += s[1];
        break;
    }
    /* Letters touch, and so do pictures, as some are cut into pieces. All else
     * would look like a part of its neighbour. */
    if (touch > A_SPACE && c->touch > A_SPACE &&
        (touch != (int)c->touch || touch == A_FRAME))
        c->x += TOUCH_GAP;
    got->x = c->x;
    c->x += got->w;
    if (!got->code || got->w) {
        c->begun = 1;
        c->fresh = 0;
        c->touch = touch;
    } else if (got->code != C_STYLE && got->code != C_LINK &&
               got->code != C_NOTHING && got->code != C_OBJECT) {
        c->touch = NOTHING_THERE;
    }
}

/* ---- making the lines --------------------------------------------------- */

static struct lines *lines_made(struct page *p)
{
    return &p->sets[p->making];
}

void free_lines(struct page *p, int set)
{
    struct lines *l = &p->sets[set];
    for (int i = 0; i < LINE_PIECES; i++) {
        free(l->pieces[i]);
        l->pieces[i] = 0;
    }
    l->count = 0;
}

/* From the first one on. */
void start_lines(struct page *p)
{
    struct lines *l = lines_made(p);
    memset(&p->cursor, 0, sizeof(p->cursor));
    l->count = l->end = 0;
    p->laid_out = p->stopped = p->is_short = 0;
    p->can_bend = p->own_line = p->has_image = 0;
    p->cell_before = 0;
    p->aligned = 0;
    p->first = p->cursor;
    p->first_x = p->above = p->below = 0;
    p->y = l->height = TOP;
    p->gap_done = 0;
    p->area = MARGIN;
    p->indent = p->centred = 0;
    p->edge = p->width - MARGIN;
    p->is_measured = !p->table_list.count;
    p->ruler = p->cursor;
    p->cell = -1;
    /* If the page has been cut, only the end of it may be left. */
    if (p->table_list.count)
        p->tables[0].in[p->making].around = MARGIN;
}

/* The pictures as large as they are known to be now. Dots in another size than
 * this are of no use any more, once these lines are shown. */
static void fit_images(struct page *p)
{
    for (int i = 0; i < p->image_list.count; i++)
        fit_image(p, &p->images[i], p->making);
    p->changed = 0;
    p->fitted++;
}

static void drop_dots(struct page *p)
{
    for (int i = 0; i < p->image_list.count; i++) {
        struct image *m = &p->images[i];
        if (m->dots.w != m->box[p->shown].w ||
            m->dots.h != m->box[p->shown].h) {
            free(m->dots.words);
            m->dots = (struct bitmap){ 0, 0, 0 };
        }
    }
}

void html_width(struct page *p, int width)
{
    if (width == p->width)
        return;
    p->width = width;
    if (!p->done) {
        fit_images(p);
        return;
    }
    if (p->making != p->shown)
        free_lines(p, p->making);
    p->making = p->shown;
    fit_images(p);
    drop_dots(p);
    start_lines(p);
}

int html_is_changed(const struct page *p)
{
    return p->changed && p->laid_out && p->making == p->shown;
}

void html_again(struct page *p)
{
    p->making = 1 - p->shown;
    fit_images(p);
    start_lines(p);
}

int html_has_old(const struct page *p)
{
    return p->making != p->shown;
}

void html_replace(struct page *p)
{
    free_lines(p, p->shown);
    p->shown = p->making;
    p->fitted++;
    drop_dots(p);
}

/* Where blocks begin now. */
static int block_x(const struct page *p)
{
    return p->area + p->indent;
}

static struct cursor line_start(const struct line *l)
{
    struct cursor c = { l->at, (int)l->x, (int)l->link, 0, l->style, 0, 0,
                        NOTHING_THERE };
    return c;
}

/* The line is over: it goes up to this place, where the next one begins, and
 * its last letter to x. */
static void end_line(struct page *p, const struct cursor *next, int x)
{
    struct lines *set = lines_made(p);
    int i = set->count >> LINE_BITS;
    if (i < LINE_PIECES && !set->pieces[i])
        set->pieces[i] = malloc(sizeof(struct line) << LINE_BITS);
    if (i == LINE_PIECES || !set->pieces[i]) {
        p->failed = 1;
        return;
    }
    /* But two lines with nothing else than pictures belong together: some are
     * cut into pieces. */
    if (p->has_image && set->count && !p->gap_done &&
        (p->below || line_at(set, set->count - 1)->below))
        p->above += APART;
    struct line *l = line_at(set, set->count++);
    int at = p->first_x + (p->centred ? max(p->edge - x, 0) / 2 : 0);
    l->at = p->first.at;
    l->link = (unsigned)p->first.link & 0xFFFFFF;
    l->style = p->first.style;
    l->x = (unsigned)limit(at, 0, 1023);
    l->y = p->y;
    l->above = (unsigned)p->above & 0x3FFF;
    l->below = (unsigned)p->below & 0xFF;
    p->y += p->above + p->below;
    set->height = p->y;
    set->end = next->at;

    p->cursor = *next;
    p->cursor.begun = p->cursor.fresh = 0;
    p->cursor.touch = NOTHING_THERE;
    p->cursor.x = block_x(p);
    p->first = p->cursor;
    p->above = p->below = p->gap_done = 0;
    p->can_bend = p->own_line = p->has_image = 0;
}

/* A gap above the next line, but only the largest of all that come together,
 * and none at the top of the page. */
static void add_gap(struct page *p, int gap)
{
    if (lines_made(p)->count && gap > p->gap_done) {
        p->y += gap - p->gap_done;
        p->gap_done = gap;
    }
}

/* The next word goes to a new line, or if there is only one in this line, what
 * is left of it. */
static void bend_line(struct page *p, const struct cursor *here)
{
    if (p->can_bend) {
        struct cursor next = p->bend;
        int gap = p->bend.fresh && p->has_image ? TALL_GAP : 0;
        p->above = p->bend_above;
        p->below = p->bend_below;
        end_line(p, &next, p->bend_x);
        add_gap(p, gap);                /* a picture in another cell isn't the
                                         * next piece of this one */
    } else {
        end_line(p, here, here->x);
    }
}

/* The same before a code that asks for a new line. That line begins with the
 * code, so that its place is that of the names before it. */
static void end_before(struct page *p, const struct cursor *code)
{
    int behind = p->cursor.at;
    end_line(p, code, code->x);
    p->cursor.at = behind;
}

/* From here on the next line can begin, and this one would end at x. */
static void may_bend(struct page *p, const struct cursor *here, int x)
{
    p->can_bend = 1;
    p->bend = *here;
    p->bend_x = x;
    p->bend_above = p->above;
    p->bend_below = p->below;
}

/* A letter, a thing or a line across. */
static void add_piece(struct page *p, const struct cursor *before,
                      const struct piece *got)
{
    int above, below, space = !got->code && got->c == ' ', alone = 0;
    int edge = p->edge + (p->cursor.style & EXACT ? WIDER : 0);
    if (got->code == C_OBJECT) {
        const struct image *m =
            image_of(p, &p->objects[number(got->data)]);
        if (!got->w)
            return;
        /* Beside a large picture there would only be a narrow strip. */
        alone = m && m->box[p->making].w * 2 > p->edge - block_x(p);
        if (before->touch > A_SPACE)    /* there is no space */
            may_bend(p, before, before->x);
    }
    /* The free dot at the right of a letter may be outside. */
    if (before->begun && !space &&
        (got->x + got->w - !got->code > edge ||
         ((alone || p->own_line) && !before->fresh))) {
        bend_line(p, before);
        return;
    }
    if (got->code) {
        above = got->room.above;
        below = got->room.below;
    } else {
        int font = style_font(p->cursor.style);
        above = fonts[font].above;
        /* Rows of pictures are as far from each other as the pictures. */
        below = space && p->has_image ? APART : fonts[font].below;
    }
    if (!before->begun) {
        p->first_x = got->x;
        p->above = above;
        p->below = below;
    }
    p->above = max(p->above, above);
    p->below = max(p->below, below);
    if (!space)
        p->own_line = alone;
    p->has_image |= got->code == C_OBJECT && !got->room.below;
    if (space || got->code)
        may_bend(p, &p->cursor, space ? got->x : p->cursor.x);
}

static void begin_block(struct page *p, const struct cursor *before,
                        const unsigned char *data)
{
    if (before->begun && !before->fresh)
        end_before(p, before);
    if (!before->fresh) {               /* in a cell, it is on its line */
        if (lines_made(p)->count)
            p->y += (data[0] - 1) * (fonts[SMALL].above + fonts[SMALL].below);
        add_gap(p, data[1]);
    }
    int room = p->width - MARGIN - p->area;
    p->indent = limit(data[2], 0, room - NARROW);
    p->edge = p->width - MARGIN;
    p->edge -= limit(data[3], 0, room - p->indent - NARROW);
    p->centred = data[4] && !p->aligned;
    if (!p->cursor.begun)
        p->cursor.x = block_x(p);
}

static void begin_table(struct page *p, const unsigned char *data)
{
    struct table *table = &p->tables[number(data)];
    int set = p->making, last = table->columns - 1, room, wide;
    struct columns *t = &table->in[set];
    t->around = (short)p->area;
    t->around_aligned = (unsigned char)p->aligned;
    room = p->width - MARGIN - p->area;
    t->left = (short)(p->area + limit(data[2], 0, room - NARROW));
    t->aligned = 0;
    t->gap = CELL_GAP;
    p->cell_before = 0;
    p->area = t->left;
    p->indent = 0;
    if (last < 1 || last >= COLUMNS || table->tall < last)
        return;
    wide = table->tall == last ? LAST_CELL : min(t->wide[last], LAST_CELL);
    wide = max(wide, t->thing);
    while (t->left + column_x(table, set, last) + wide > p->width - MARGIN)
        if (--t->gap < LEAST_GAP)
            break;
    t->aligned = t->gap >= LEAST_GAP;
    if (!t->aligned)
        t->gap = CELL_GAP;
}

static void begin_cell(struct page *p, const struct cursor *before,
                       const unsigned char *data)
{
    const struct table *t = &p->tables[number(data)];
    int now = data[3] & (TALL | LONG), aligned = t->in[p->making].aligned;
    int own_line = now || data[2] == NO_COLUMN || p->cell_before;
    int gap = now == TALL || p->cell_before == TALL, was_aligned = p->aligned;
    /* A text with several lines would only begin at the foot of a picture. */
    if (now == TALL && before->begun && p->above > BESIDE)
        aligned = 0;
    p->aligned = aligned && data[2] != NO_COLUMN;
    p->area = t->in[p->making].left +
              (p->aligned ? column_x(t, p->making, data[2]) : 0);
    p->indent = 0;
    if (p->aligned)
        p->centred = 0;
    if (before->begun && !before->fresh && !p->aligned && own_line) {
        end_before(p, before);
        add_gap(p, gap ? TALL_GAP : 0);
    }
    if (p->cursor.begun)
        may_bend(p, &p->cursor, before->x);
    else
        p->cursor.x = p->area;
    if (!before->begun && !(p->aligned && was_aligned) && gap)
        add_gap(p, ROW_GAP);
    p->cell_before = now;
}

/* There can't be more lines. A quarter of them goes again, so that others have
 * some memory as well, and there is room for the one that says so. */
static void stop_here(struct page *p)
{
    struct lines *set = lines_made(p);
    int count = set->count / 4 * 3;
    const struct line *l = line_at(set, count);
    p->is_short = !set->pieces[LINE_PIECES - 1];
    for (int i = (count >> LINE_BITS) + 1; i < LINE_PIECES; i++) {
        free(set->pieces[i]);
        set->pieces[i] = 0;
    }
    set->count = count;
    p->failed = 0;
    p->stopped = 1;
    p->first = p->cursor = line_start(l);
    p->above = p->below = p->gap_done = 0;
    p->can_bend = p->own_line = p->has_image = 0;
    p->y = l->y;
    cut_contents(p, l);
}

/* ---- the columns of tables ---------------------------------------------- */

/* The ruler has come through a cell that is so wide. If that has several lines,
 * it doesn't matter. */
static void end_cell(struct page *p, int wide)
{
    if (p->cell < 0)
        return;
    unsigned char *flags = contents_at(p, p->cell);
    struct table *table = &p->tables[number(flags - 3)];
    struct columns *t = &table->in[p->making];
    int column = flags[-1];
    p->cell = -1;
    if (column == table->columns - 1)
        t->thing = (short)max(t->thing, p->thing);
    if (*flags & TALL)
        return;
    *flags = (unsigned char)((*flags & ACROSS) |
                             (wide > LONG_WIDTH ? LONG : 0));
    if (column < COLUMNS && !(*flags & ACROSS))
        t->wide[column] = (short)max(t->wide[column], min(wide, 30000));
}

/* Before there are any lines: go through the contents, and see how wide all
 * cells are with the pictures as they are now. */
static void measure_tables(struct page *p)
{
    struct cursor *c = &p->ruler;
    struct columns *t;
    struct piece got;
    for (int left = STEP; left > 0 && c->at < p->length; left--) {
        int wide = c->x;
        next_piece(p, p->making, c, &got);
        switch (got.code) {
        case C_TABLE:
            p->cell = -1;               /* the one around it is tall */
            t = &p->tables[number(got.data)].in[p->making];
            memset(t->wide, 0, sizeof(t->wide));
            t->thing = 0;
            break;
        case C_CELL:
        case C_END_TABLE:
            end_cell(p, wide);
            if (got.code == C_CELL)
                p->cell = c->at - 1;
            p->thing = c->x = 0;
            c->begun = 1;               /* so that its indent counts */
            break;
        case C_RULE:
            c->x = got.x;               /* it takes what is left */
            break;
        case C_OBJECT:
            p->thing = max(p->thing, got.w);
            break;
        }
    }
    p->is_measured = c->at >= p->length;
}

/* ---- some more lines ---------------------------------------------------- */

void make_lines(struct page *p)
{
    struct piece got;
    if (!p->is_measured) {
        measure_tables(p);
        return;
    }
    for (int left = STEP; left > 0 && !p->failed; left--) {
        struct cursor before = p->cursor;
        if (before.at >= p->length) {
            if (before.begun)
                end_line(p, &before, before.x);
            if (p->failed)
                break;
            p->y += BOTTOM;
            lines_made(p)->height = p->y;
            p->laid_out = 1;
            p->fitted++;
            return;
        }
        if (before.at - p->first.at > LINE_MOST) {
            end_line(p, &before, before.x);
            continue;
        }
        next_piece(p, p->making, &p->cursor, &got);
        switch (got.code) {
        case 0:
        case C_OBJECT:
        case C_RULE:
            add_piece(p, &before, &got);
            break;
        case C_BREAK:
            if (before.begun)
                end_before(p, &before);
            break;
        case C_BLOCK:
            begin_block(p, &before, got.data);
            break;
        case C_MARK:
            if (!before.begun)
                p->cursor.x = max(p->cursor.x - got.data[0], 1);
            break;
        case C_TABLE:
            begin_table(p, got.data);
            break;
        case C_CELL:
            begin_cell(p, &before, got.data);
            break;
        case C_END_TABLE:
            p->area = p->tables[number(got.data)].in[p->making].around;
            p->aligned =
                p->tables[number(got.data)].in[p->making].around_aligned;
            p->indent = 0;
            break;
        }
    }
    if (p->failed && p->making != p->shown) {
        html_replace(p);                /* the old ones have to go now */
        p->failed = 0;
        start_lines(p);
    } else if (p->failed && lines_made(p)->count && !p->stopped) {
        stop_here(p);
    }
}

/* ---- what is where ------------------------------------------------------ */

static const struct lines *lines_shown(const struct page *p)
{
    return &p->sets[p->shown];
}

int html_height(const struct page *p)
{
    return lines_shown(p)->height;
}

int html_is_short(const struct page *p)
{
    return p->is_short;
}

int html_last(const struct page *p)
{
    return p->length;
}

/* The last line that begins there or before, by its place or its height; or
 * the first one. -1 if there is none. */
static int line_with(const struct page *p, int place, int y)
{
    int low = 0, high = lines_shown(p)->count;
    while (high - low > 1) {
        int middle = (low + high) / 2;
        const struct line *l = line_at(lines_shown(p), middle);
        if (place < 0 ? l->y <= y : l->at <= place)
            low = middle;
        else
            high = middle;
    }
    return high ? low : -1;
}

/* Where a line ends. */
static int end_of(const struct page *p, int line)
{
    const struct lines *l = lines_shown(p);
    return line + 1 < l->count ? line_at(l, line + 1)->at : l->end;
}

static int height_of(const struct line *l)
{
    return (int)(l->above + l->below);
}

int html_place(const struct page *p, int y)
{
    int i = line_with(p, -1, y);
    return i < 0 ? 0 : line_at(lines_shown(p), i)->at;
}

int html_top_of(const struct page *p, int place)
{
    int i = line_with(p, place, 0), whole = p->laid_out || html_has_old(p);
    if (i < 0 || (!whole && place >= lines_shown(p)->end))
        return whole ? 0 : -1;
    return line_at(lines_shown(p), i)->y;
}

int html_foot_of(const struct page *p, int place)
{
    int i = line_with(p, place, 0), top = html_top_of(p, place);
    return i < 0 || top < 0 ? top
                            : top + (int)line_at(lines_shown(p), i)->above;
}

int html_end_of(const struct page *p, int place)
{
    int i = line_with(p, place, 0);
    int top = html_top_of(p, place);
    return i < 0 || top < 0 ? top
                            : top + height_of(line_at(lines_shown(p), i));
}

void each_image(const struct page *p, int top, int bottom,
                void use(int image))
{
    const struct lines *l = lines_shown(p);
    struct piece got;
    for (int i = max(line_with(p, -1, top), 0);
         i < l->count && line_at(l, i)->y < bottom; i++) {
        struct cursor c = line_start(line_at(l, i));
        int end = height_of(line_at(l, i)) ? end_of(p, i) : 0;
        while (c.at < end && c.x < p->width) {
            next_piece(p, p->shown, &c, &got);
            int image = got.code == C_OBJECT
                        ? p->objects[number(got.data)].image : -1;
            if (image >= 0)
                use(image);
        }
    }
}

static int has_letter(const struct page *p, int line)
{
    struct cursor c = line_start(line_at(lines_shown(p), line));
    struct piece got;
    int end = end_of(p, line);
    while (c.at < end && c.x < p->width) {
        next_piece(p, p->shown, &c, &got);
        if (!got.code && is_seen_letter(got.c))
            return 1;
    }
    return 0;
}

int html_text_at(const struct page *p, int y, int bottom, int *is_text)
{
    const struct lines *l = lines_shown(p);
    for (int i = max(line_with(p, -1, y), 0);
         i < l->count && line_at(l, i)->y < bottom; i++)
        if (line_at(l, i)->y >= y && height_of(line_at(l, i)) &&
            has_letter(p, i)) {
            *is_text = 1;
            return line_at(l, i)->at;
        }
    *is_text = 0;
    return html_place(p, y);
}

int html_name(const struct page *p, const char *name)
{
    for (int i = 0; i < p->place_list.count; i++)
        if (strcmp(p->strings + p->places[i].name, name) == 0)
            return p->places[i].at;
    return !*name || strcmp(name, "top") == 0 ? 0 : -1;
}

struct spot html_look(const struct page *p, int x, int y)
{
    struct spot s = { 0, -1, -1, -1 };
    int i = line_with(p, -1, y);
    if (i < 0)
        return s;
    const struct lines *lines = lines_shown(p);
    const struct line *l = line_at(lines, i);
    int bottom = l->y + height_of(l), in_line = y >= l->y && y < bottom;
    /* Between two lines, the closer one. */
    if (i + 1 < lines->count && line_at(lines, i + 1)->y - y < y - bottom)
        l = line_at(lines, ++i);
    struct cursor c = line_start(l);
    struct piece got;
    int end = end_of(p, i), found = 0;
    while (c.at < end && c.x < p->width) {
        int at = c.at, inside;
        next_piece(p, p->shown, &c, &got);
        if (got.code && !got.w)
            continue;
        if (!found || x >= got.x + got.w / 2)
            s.place = x >= got.x + got.w / 2 ? c.at : at;
        found = 1;
        inside = in_line && x >= got.x && x < got.x + got.w;
        if (!inside)
            continue;
        s.control = s.image = -1;
        if (got.code == C_OBJECT) {
            s.control = p->objects[number(got.data)].control;
            s.image = p->objects[number(got.data)].image;
        }
        if (s.control < 0)
            s.control = box_of(p, c.link);
        if (s.control < 0)
            s.link = c.link - 1;
    }
    if (!found)
        s.place = l->at;
    return s;
}

static int in_word(unsigned c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || c == '_' ||
           (c >= 0xC0 && (c < 0x2000 || c >= 0x3040));
}

void html_word(const struct page *p, int place, int *from, int *to)
{
    int i = line_with(p, place, 0);
    *from = *to = place;
    if (i < 0)
        return;
    struct cursor c = line_start(line_at(lines_shown(p), i));
    struct piece got;
    int start = -1, end = end_of(p, i);
    while (c.at < end) {
        int at = c.at;
        next_piece(p, p->shown, &c, &got);
        if (!got.code && in_word(got.c)) {
            if (start < 0)
                start = at;
            if (c.at >= place && start <= place) {
                *from = start;
                *to = c.at;
            }
        } else if (got.w) {
            if (at >= place)
                return;
            start = -1;
        }
    }
}

/* This knows nothing of widths, which would take long for a whole page, and
 * takes as many letters at a time as follow each other. */
int html_copy(const struct page *p, int from, int to, char *text)
{
    int n = 0, lines = 0, new_cell = 0, last = 0;
    char end = ' ';
    to = min(to, p->length);
    while (from < to) {
        const unsigned char *at = contents_at(p, from), *data = at + 1;
        const char *s = (const char *)at;
        int code = *at < ' ' ? *at : 0, length = 0;
        int most = min(to - from, PIECE_SIZE - (from & (PIECE_SIZE - 1)));
        switch (code) {
        case 0:
            if (at[0] == 0xC2 && at[1] == 0xA0) {       /* it can't be bent */
                from += 2;
                s = " ";
                length = 1;
                break;
            }
            do
                length++;
            while (length < most && at[length] >= ' ' && at[length] != 0xC2);
            from += length;
            break;
        case C_OBJECT:
            if (p->objects[number(data)].control < 0) {
                s = p->strings + p->objects[number(data)].text;
                length = (int)strlen(s);
            }
            break;
        case C_SPACE:
            s = " ";
            length = 1;
            break;
        case C_BREAK:
            lines++;
            break;
        case C_BLOCK:
            if (!new_cell)
                lines += data[0] + (data[1] >= PARAGRAPH);
            break;
        case C_CELL:
            new_cell = 1;
            break;
        }
        if (code)
            from += 1 + code_length[code];
        if (!length)
            continue;
        /* What is between two cells or lines comes only before something. */
        if (n && !lines && new_cell) {
            if (text)
                text[n] = '\t';
            n++;
        }
        else if (n && !lines && (code || last) && *s != ' ' && end != ' ') {
            if (text)                   /* as on the screen */
                text[n] = ' ';
            n++;
        }
        for (; n && lines; lines--, n++)
            if (text)
                text[n] = '\n';
        lines = new_cell = 0;
        if (text)
            memcpy(text + n, s, (size_t)length);
        n += length;
        end = s[length - 1];
        last = code;
    }
    return n;
}

/* The same for what describes a picture, as long as that is all there is of it.
 * A word can't go on behind something else that can be seen. */
static int find_in_object(const struct page *p, const struct object *o,
                          struct finder *f, int place)
{
    const char *s = p->strings + o->text;
    struct extent room;
    uint32_t c;
    int found = 0;
    measure(p, o, 0, p->shown, &room);
    if (o->control >= 0 || !room.w)
        return 0;
    if (!room.framed || !*s)
        return find_letter(f, 0, place);
    find_letter(f, ' ', place);
    while (*s && !found) {
        s += utf8_get(s, 4, &c);
        found = find_letter(f, c, place);
    }
    find_letter(f, ' ', place);
    return found;
}

int html_find(const struct page *p, const char *word, int *from, int *to)
{
    struct finder f;
    int at = *from, found = 0;
    find_begin(&f, word, plain_letter);
    while (at < p->length && !found) {
        const unsigned char *s = contents_at(p, at);
        int place = at;
        uint32_t c = *s;
        at += c >= 0x80 ? utf8_get((const char *)s, 4, &c)
                        : c < ' ' ? 1 + code_length[c] : 1;
        if (c == C_OBJECT)
            found = find_in_object(p, &p->objects[number(s + 1)], &f, place);
        else if (c >= ' ')
            found = find_letter(&f, c, place);
        else if (c == C_BREAK || c == C_BLOCK || c == C_CELL || c == C_SPACE)
            find_letter(&f, ' ', place);
    }
    if (found) {
        *from = f.from;
        *to = at;
    }
    return found;
}

int html_next_link(const struct page *p, int *from, int *to)
{
    int link = 0, at = *to, next;
    for (; at < p->length; at = next) {
        const unsigned char *s = contents_at(p, at);
        next = at + (*s < ' ' ? 1 + code_length[*s] : 1);
        if (*s != C_LINK)
            continue;
        if (link)
            break;
        link = s[1] | s[2] << 8 | s[3] << 16;
        link = is_link(p, link) ? link : 0;
        *from = next;
    }
    *to = at;
    return link - 1;
}

const struct bitmap *html_picture(const struct page *p, int from, int to)
{
    const struct bitmap *found = 0;
    while (from < min(to, p->length)) {
        const unsigned char *at = contents_at(p, from);
        from += *at < ' ' ? 1 + code_length[*at] : 1;
        if (*at == C_OBJECT && !found) {
            int image = p->objects[number(at + 1)].image;
            found = image < 0 ? 0 : &p->images[image].dots;
            if (found && found->words)
                continue;
            return 0;
        }
        if (*at == C_OBJECT || *at > ' ')
            return 0;
    }
    return found;
}

/* ---- drawing ------------------------------------------------------------ */

/* Letters in one style, one after the other. */
struct run {
    const char *s;
    int n, x, style, link;
};

static void draw_run(const struct run *r, const struct line *l)
{
    int font = style_font(r->style), foot = l->y + (int)l->above;
    int raised = r->style & RAISED ? 3 : r->style & LOWERED ? -2 : 0;
    int y = foot - fonts[font].foot - raised;
    int end = draw_styled(font, r->x, y, r->s, r->n,
                          (r->style & THICK ? BOLD : 0) |
                          (r->link ? UNDERLINED : 0));
    if (r->style & STRUCK)
        fill(r->x, foot - raised - 3, end - r->x - 1, 1, BLACK);
}

/* Where a control is that has been found in a line, with its frame. */
static struct rect control_rect(const struct piece *got, const struct line *l)
{
    int above = got->room.above - 1, below = got->room.below - 1;
    return (struct rect){ got->x, l->y + (int)l->above - above, got->w,
                          above + below };
}

struct rect html_rect(const struct page *p, int control)
{
    int at = p->controls[control].at, i = at < 0 ? -1 : line_with(p, at, 0);
    if (i >= 0 && at < end_of(p, i)) {
        const struct line *l = line_at(lines_shown(p), i);
        struct cursor c = line_start(l);
        struct piece got;
        /* Only spaces go on outside of the window, and they can be many. */
        while (c.at <= at && c.x < p->width) {
            int found = c.at == at;
            next_piece(p, p->shown, &c, &got);
            if (found)
                return control_rect(&got, l);
        }
    }
    return (struct rect){ 0, 0, 0, 0 };
}

/* A picture that is there, or the room for it with its text in a frame. */
static void draw_image(const struct image *m, int set, int x, int y,
                       const char *text, int linked)
{
    int w = m->box[set].w, h = m->box[set].h;
    if (linked)
        frame(x, y, w + 2, h + 2);
    x += linked;
    y += linked;
    if (m->dots.words && m->dots.w == w && m->dots.h == h) {
        draw_bitmap(&m->dots, x, y);
        return;
    }
    if (w <= 2 || h <= 2)               /* perhaps it is white */
        return;
    if (!*text && (w <= 20 || h <= 18)) {       /* not like a box to tick */
        fill(x, y, w, h, LIGHT_GREY);
        return;
    }
    if (!linked)
        frame(x, y, w, h);
    if (!*text)
        draw_picture(&art[PICTURE_SIGN], x + 4, y + 4, 0);
    struct rect in = { x + 4, y + 2, w - 8, h - 4 };
    if (in.w >= 10 && in.h >= SMALL_HEIGHT - 2) {
        struct rect before = clip_to(&in);
        draw_paragraph(SMALL, in.x, in.y, in.w, text, 0);
        clip_back(&before);
    }
}

/* What a list to choose from shows of it. */
static void draw_pick(const struct page *p, const struct control *k,
                      const struct rect *r, int foot, int active)
{
    char text[40];
    const char *chosen = "";
    int count = 0, x = r->x + r->w - 14, color = k->grey ? GREY : BLACK;
    for (int i = 0; i < k->items; i++) {
        const struct item *item = &p->items[k->first + i];
        if (item->state & ITEM_ON) {
            chosen = p->strings + item->label;
            count++;
        }
    }
    if (count != 1) {
        snprintf(text, sizeof(text), "%d chosen", count);
        chosen = count ? text : NONE_CHOSEN;
    }
    /* With a shadow, as the menu that it is a part of. */
    fill(r->x + 2, r->y + r->h - 1, r->w - 2, 1, BLACK);
    fill(r->x + r->w - 1, r->y + 2, 1, r->h - 2, BLACK);
    frame(r->x, r->y, r->w - 1, r->h - 1);
    draw_text_in(SYSTEM, r->x + 8, foot - 12, r->w - 32, chosen, color, LEFT);
    for (int i = 0; i < 4; i++)
        fill(x - 3 + i, r->y + r->h / 2 - 2 + i, 7 - 2 * i, 1, color);
    if (active)
        fill(r->x + 1, r->y + 1, r->w - 3, r->h - 3, INVERTED);
}

/* What a picture shows, and a button or something else to use. */
static void draw_object(const struct page *p, const struct piece *got,
                        int link, const struct line *l, const struct marks *m)
{
    const struct object *o = &p->objects[number(got->data)];
    const struct image *image = image_of(p, o);
    const char *text = p->strings + o->text;
    int foot = l->y + (int)l->above;
    if (o->control < 0 && !got->room.framed) {
        if (image && got->w)
            draw_image(image, p->shown, got->x, foot - got->room.above, text,
                       link != 0);
        return;
    }
    if (o->control < 0) {
        int y = foot - text_frame.above + 1, w = got->w - 1;
        int h = text_frame.above + text_frame.below - 2;
        if (!*text) {
            draw_picture(&art[PICTURE_SIGN], got->x, y, 0);
            return;
        }
        frame(got->x, y, w, h);
        draw_text_in(SMALL, got->x + 4, foot - 9, w - 7, text, BLACK, LEFT);
        if (link)                       /* a shadow, as on a button */
            fill(got->x + 1, y + h, w, 1, BLACK);
        if (link)
            fill(got->x + w, y + 1, 1, h, BLACK);
        return;
    }
    const struct control *k = &p->controls[o->control];
    const struct rect r = control_rect(got, l);
    switch (k->kind) {
    case BUTTON:
        fill_round(r.x, r.y, r.w, r.h, 6, BLACK);
        fill_round(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 5, WHITE);
        draw_text_in(SYSTEM, r.x + 4, foot - 12, r.w - 8, text, BLACK, CENTER);
        break;
    case FIELD:
        frame(r.x, r.y, r.w, r.h);
        if (o->control != m->control) {
            struct rect in = { r.x + 3, r.y + 1, r.w - 6, r.h - 2 };
            struct rect before = clip_to(&in);
            if (*k->value)
                draw_text(SMALL, in.x + 1, foot - 9, k->value, BLACK);
            else                        /* what it is for */
                draw_text(SYSTEM, in.x + 1, foot - 12, text, GREY);
            clip_back(&before);
        }
        break;
    case BOX:
        frame(r.x, r.y, 9, 9);
        if (k->on) {
            draw_line(r.x + 1, r.y + 1, r.x + 7, r.y + 7, 1);
            draw_line(r.x + 7, r.y + 1, r.x + 1, r.y + 7, 1);
        }
        break;
    case CHOICE:
        fill_oval(r.x, r.y, 9, 9, BLACK);
        fill_oval(r.x + 1, r.y + 1, 7, 7, WHITE);
        if (k->on)
            fill_oval(r.x + 3, r.y + 3, 3, 3, BLACK);
        break;
    case PICK:
        draw_pick(p, k, &r, foot, o->control == m->control);
        break;
    default:
        break;
    }
}

/* From one dot to another in a line, and how much that takes above and below
 * the foot of its letters. */
struct part {
    int from, to, above, below;
    int first, letters;         /* is the first of it a letter, or any? */
};

static void make_longer(struct part *part, const struct piece *got, int style)
{
    int font = style_font(style);
    if (!part->to) {
        part->from = got->x;
        part->first = !got->code;
    }
    part->letters |= !got->code;
    part->to = got->x + got->w;
    part->above = max(part->above, got->code ? got->room.above
                                             : fonts[font].above);
    part->below = max(part->below, got->code ? got->room.below
                                             : fonts[font].below);
}

/* A letter begins at its very first dot, so one more at the left. */
static struct rect rect_of(const struct part *part, int y, int h)
{
    return (struct rect){ part->from - part->first, y,
                          part->to - part->from + part->first, h };
}

static void invert(const struct part *part, int y, int h)
{
    struct rect r = rect_of(part, y, h);
    if (part->to)
        fill(r.x, r.y, r.w, r.h, INVERTED);
}

/* A link, or what there is of it in one line, has ended. */
static void tell_link(const struct marks *m, int link, struct part *part,
                      int foot)
{
    struct rect r = rect_of(part, foot - part->above,
                            part->above + part->below);
    if (part->to && m->at_link)
        m->at_link(link - 1, &r);
    *part = (struct part){ 0 };
}

static void draw_line_of(const struct page *p, int i, const struct marks *m)
{
    const struct line *l = line_at(lines_shown(p), i);
    struct cursor c = line_start(l);
    struct run r = { 0, 0, 0, 0, 0 };
    struct piece got;
    struct part selected = { 0 }, held = { 0 }, linked = { 0 };
    int end = end_of(p, i), foot = l->y + (int)l->above, last = 0;
    /* Any number of spaces can go on outside of the window. */
    while (c.at < end && c.x < p->width) {
        const char *s = (const char *)contents_at(p, c.at);
        int at = c.at;
        next_piece(p, p->shown, &c, &got);
        int link = is_link(p, c.link) ? c.link : 0;
        if (!got.code && !got.w)
            continue;
        if (r.n && (got.code || s != r.s + r.n)) {
            draw_run(&r, l);
            r.n = 0;
        }
        if (!got.code) {
            if (!r.n)
                r = (struct run){ s, 0, got.x, c.style, link };
            r.n += c.at - at;
        } else if (got.code == C_OBJECT) {
            draw_object(p, &got, link, l, m);
        } else if (got.code == C_RULE) {
            fill(got.x, l->y, got.w, 1, BLACK);
        }
        if (got.w && at >= m->from && at < m->to)
            make_longer(&selected, &got, c.style);
        if (got.w && c.link && c.link == m->link + 1)
            make_longer(&held, &got, c.style);
        if (link != last)
            tell_link(m, last, &linked, foot);
        if (got.w && link)
            make_longer(&linked, &got, c.style);
        last = link;
    }
    tell_link(m, last, &linked, foot);
    /* The space between two lines isn't to be seen. */
    while (r.n && r.s[r.n - 1] == ' ')
        r.n--;
    draw_run(&r, l);
    invert(&selected, l->y, height_of(l));
    /* The line below "gypy" is further down than others. */
    invert(&held, foot - held.above, held.above + held.below + held.letters);
}

void html_draw(const struct page *p, int top, int bottom,
               const struct marks *m)
{
    const struct lines *lines = lines_shown(p);
    const struct rect here = { 0, top, p->width, bottom - top };
    /* What a line on another page has here isn't wanted. */
    int over = on_paper ? 0 : OVER;
    int i = max(line_with(p, -1, top - over), 0);
    for (; i < lines->count && line_at(lines, i)->y < bottom + over; i++) {
        const struct line *l = line_at(lines, i);
        int h = height_of(l);
        if (!h || !is_seen(0, l->y - OVER, p->width, h + 2 * OVER))
            continue;
        /* One that goes on on another page ends exactly there. */
        struct rect before = here;
        int is_cut = on_paper && (l->y < top || l->y + h > bottom);
        if (is_cut)
            before = clip_to(&here);
        draw_line_of(p, i, m);
        if (is_cut)
            clip_back(&before);
    }
}

/* ---- pages of paper ----------------------------------------------------- */

int html_page_start(const struct page *p, int y)
{
    const struct lines *lines = lines_shown(p);
    for (int i = max(line_with(p, -1, y), 0); i < lines->count; i++) {
        const struct line *l = line_at(lines, i);
        if (height_of(l) && l->y + height_of(l) > y)
            return max(l->y, y);
    }
    return -1;
}

int html_page_end(const struct page *p, int start, int h)
{
    const struct lines *lines = lines_shown(p);
    int i = max(line_with(p, -1, start), 0), end = start + h;
    while (i < lines->count &&
           line_at(lines, i)->y + height_of(line_at(lines, i)) <= end)
        i++;
    if (i == lines->count)
        return html_height(p);
    return line_at(lines, i)->y > start ? line_at(lines, i)->y : end;
}
