#include "page.h"

/*
 * Showing a page: from its contents to lines as wide as a window, and from
 * there to the screen. See page.h.
 */

#define MARGIN     10           /* at both sides */
#define TOP        8
#define BOTTOM     10
#define STEP       1500         /* so many letters at a time */
#define CELL_GAP   14           /* between two cells. If need be it is less, */
#define LEAST_GAP  5            /* for columns that are below each other */
#define TALL_GAP   7            /* where the cells of a row are below each */
#define ROW_GAP    10           /* other; and between such rows */
#define LAST_CELL  130          /* so much is enough for the last column: it
                                 * can have several lines */
#define WIDER      6            /* a text with 80 columns fits into the largest
                                 * window if its right margin is less */
#define NARROW     70           /* no indent makes a line shorter than that */
#define OVER       2            /* raised and lowered letters reach so far into
                                 * the lines beside them */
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
    [CHOICE] = { 9, 3 }, [HIDDEN] = { 0, 0 },
}, picture = { 11, 5 };

/* ---- letters and things ------------------------------------------------- */

static int style_font(int style)
{
    return style & CODE ? TERMINAL : style & BIG ? SYSTEM : SMALL;
}

int letter_width(int style, unsigned c)
{
    int font = style_font(style);
    return char_width(font, c) + (style & THICK && font != TERMINAL);
}

static int number(const unsigned char *data)
{
    return data[0] | data[1] << 8;
}

/* Where a column begins, from the left of its table. */
static int column_x(const struct table *t, int column)
{
    int x = 0;
    for (int i = 0; i < column && i < COLUMNS; i++)
        if (t->wide[i])
            x += t->wide[i] + t->gap;
    return x;
}

/* Where a cell is that isn't the first thing in its line. With `fresh` it is
 * the first one in another cell. */
static int cell_x(const struct page *p, const unsigned char *data, int x,
                  int fresh)
{
    const struct table *t = &p->tables[number(data)];
    x += fresh ? 0 : t->gap;
    return t->aligned && data[2] != NO_COLUMN
           ? max(x, t->left + column_x(t, data[2])) : x;
}

/* What a cursor has come past. */
struct piece {
    int code;                   /* or 0 for a letter */
    const unsigned char *data;  /* what is behind the code */
    unsigned c;                 /* or the letter */
    int x, w;
};

/* Come past the next letter or code. Where the first thing of a line is, the
 * codes before it say: that is only for who makes the lines. */
static void next_piece(const struct page *p, struct cursor *c,
                       struct piece *got)
{
    const unsigned char *s = contents_at(p, c->at);
    got->code = *s < ' ' ? *s : 0;
    got->data = s + 1;
    got->w = 0;
    if (!got->code) {
        uint32_t letter = 0;
        c->at += utf8_get((const char *)s, 4, &letter);
        got->c = letter;
        got->w = letter_width(c->style, letter);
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
        got->w = min(p->objects[number(s + 1)].wide, p->width - 2 * MARGIN);
        break;
    case C_RULE:
        got->w = max(p->width - MARGIN - c->x, 1);
        break;
    case C_CELL:
        if (c->begun)
            c->x = cell_x(p, got->data, c->x, c->fresh);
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
    got->x = c->x;
    c->x += got->w;
    if (!got->code || got->w) {
        c->begun = 1;
        c->fresh = 0;
    }
}

/* ---- making the lines --------------------------------------------------- */

void start_lines(struct page *p)
{
    memset(&p->cursor, 0, sizeof(p->cursor));
    p->line_count = 0;
    p->laid_out = p->stopped = p->is_short = 0;
    p->can_bend = p->has_control = 0;
    p->cell_before = 0;
    p->aligned = 0;
    p->first = p->cursor;
    p->first_x = p->above = p->below = 0;
    p->y = TOP;
    p->gap_done = 0;
    p->area = MARGIN;
    p->indent = p->centred = 0;
    p->edge = p->width - MARGIN;
    /* If the page has been cut, only the end of it may be left. */
    if (p->table_list.count)
        p->tables[0].around = MARGIN;
}

void html_width(struct page *p, int width)
{
    if (width == p->width)
        return;
    p->width = width;
    if (p->done)
        start_lines(p);
}

/* Where blocks begin now. */
static int block_x(const struct page *p)
{
    return p->area + p->indent;
}

static struct cursor line_start(const struct line *l)
{
    struct cursor c = { l->at, l->x, (int)l->link, 0, l->style, 0, 0 };
    return c;
}

/* What is typed or pressed has to be found again. */
static void place_controls(struct page *p, const struct line *l, int end)
{
    struct cursor c = line_start(l);
    struct piece got;
    /* Only spaces go on outside of the window, and they can be many. */
    while (c.at < end && c.x < p->width) {
        next_piece(p, &c, &got);
        if (got.code != C_OBJECT)
            continue;
        int i = p->objects[number(got.data)].control;
        if (i >= 0) {
            struct control *o = &p->controls[i];
            int above = controls[o->kind].above - 1;
            o->r = (struct rect){ got.x, l->y + l->above - above, got.w,
                                  above + controls[o->kind].below - 1 };
        }
    }
}

/* The line is over: it goes up to this place, where the next one begins, and
 * its last letter to x. */
static void end_line(struct page *p, const struct cursor *next, int x)
{
    int i = p->line_count >> LINE_BITS;
    if (i == LINE_PIECES ||
        (!p->lines[i] &&
         !(p->lines[i] = malloc(sizeof(struct line) << LINE_BITS)))) {
        p->failed = 1;
        return;
    }
    struct line *l = line_at(p, p->line_count++);
    l->at = p->first.at;
    l->link = (unsigned)p->first.link & 0xFFFFFF;
    l->style = p->first.style;
    l->x = (short)(p->first_x + (p->centred ? max(p->edge - x, 0) / 2 : 0));
    l->y = p->y;
    l->above = (unsigned char)p->above;
    l->height = (unsigned char)(p->above + p->below);
    p->y += l->height;
    if (p->has_control)
        place_controls(p, l, next->at);

    p->cursor = *next;
    p->cursor.begun = p->cursor.fresh = 0;
    p->cursor.x = block_x(p);
    p->first = p->cursor;
    p->above = p->below = p->gap_done = 0;
    p->can_bend = p->has_control = 0;
}

/* The next word goes to a new line, or if there is only one in this line, what
 * is left of it. */
static void bend_line(struct page *p, const struct cursor *here)
{
    if (p->can_bend) {
        struct cursor next = p->bend;
        p->above = p->bend_above;
        p->below = p->bend_below;
        end_line(p, &next, p->bend_x);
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
static void may_bend(struct page *p, int x)
{
    p->can_bend = 1;
    p->bend = p->cursor;
    p->bend_x = x;
    p->bend_above = p->above;
    p->bend_below = p->below;
}

/* A letter, a thing or a line across. */
static void add_piece(struct page *p, const struct cursor *before,
                      const struct piece *got)
{
    int above, below, space = !got->code && got->c == ' ';
    int edge = p->edge + (p->cursor.style & EXACT ? WIDER : 0);
    /* The free dot at the right of a letter may be outside. */
    if (before->begun && !space && got->x + got->w - !got->code > edge) {
        bend_line(p, before);
        return;
    }
    if (!before->begun)
        p->first_x = got->x;
    if (got->code == C_RULE) {
        above = below = 1;
    } else if (got->code) {
        int i = p->objects[number(got->data)].control;
        above = i < 0 ? picture.above : controls[p->controls[i].kind].above;
        below = i < 0 ? picture.below : controls[p->controls[i].kind].below;
        p->has_control |= i >= 0;
    } else {
        int font = style_font(p->cursor.style);
        above = fonts[font].above;
        below = fonts[font].below;
    }
    p->above = max(p->above, above);
    p->below = max(p->below, below);
    if (space || got->code)
        may_bend(p, space ? got->x : p->cursor.x);
}

/* A gap above the next line, but only the largest of all that come together,
 * and none at the top of the page. */
static void add_gap(struct page *p, int gap)
{
    if (p->line_count && gap > p->gap_done) {
        p->y += gap - p->gap_done;
        p->gap_done = gap;
    }
}

static void begin_block(struct page *p, const struct cursor *before,
                        const unsigned char *data)
{
    if (before->begun && !before->fresh)
        end_before(p, before);
    if (!before->fresh) {               /* in a cell, it is on its line */
        if (p->line_count)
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
    struct table *t = &p->tables[number(data)];
    int last = t->columns - 1, room, wide;
    t->around = (short)p->area;
    t->around_aligned = (unsigned char)p->aligned;
    room = p->width - MARGIN - p->area;
    t->left = (short)(p->area + limit(data[2], 0, room - NARROW));
    t->aligned = 0;
    t->gap = CELL_GAP;
    p->cell_before = 0;
    p->area = t->left;
    p->indent = 0;
    if (last < 1 || last >= COLUMNS || t->tall < last)
        return;
    wide = t->tall == last ? LAST_CELL : min(t->wide[last], LAST_CELL);
    while (t->left + column_x(t, last) + wide > p->width - MARGIN)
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
    int own_line = data[3] || data[2] == NO_COLUMN || p->cell_before;
    int gap = data[3] == TALL || p->cell_before == TALL;
    p->aligned = t->aligned && data[2] != NO_COLUMN;
    p->area = t->left + (p->aligned ? column_x(t, data[2]) : 0);
    p->indent = 0;
    if (p->aligned)
        p->centred = 0;
    if (before->begun && !before->fresh && !p->aligned && own_line) {
        end_before(p, before);
        add_gap(p, gap ? TALL_GAP : 0);
    }
    if (p->cursor.begun)
        may_bend(p, before->x);
    else
        p->cursor.x = p->area;
    if (!before->begun && !p->aligned && gap)
        add_gap(p, ROW_GAP);
    p->cell_before = data[3];
}

/* There can't be more lines. A quarter of them goes again, so that others have
 * some memory as well, and there is room for the one that says so. */
static void stop_here(struct page *p)
{
    int count = p->line_count / 4 * 3;
    const struct line *l = line_at(p, count);
    p->is_short = !p->lines[LINE_PIECES - 1];
    for (int i = (count >> LINE_BITS) + 1; i < LINE_PIECES; i++) {
        free(p->lines[i]);
        p->lines[i] = 0;
    }
    for (int i = 0; i < p->control_list.count; i++)
        if (p->controls[i].r.y >= l->y)
            p->controls[i].r = (struct rect){ 0, 0, 0, 0 };
    p->line_count = count;
    p->failed = 0;
    p->stopped = 1;
    p->first = p->cursor = line_start(l);
    p->above = p->below = p->gap_done = 0;
    p->can_bend = p->has_control = 0;
    p->y = l->y;
    cut_contents(p, l);
}

void make_lines(struct page *p)
{
    struct piece got;
    for (int left = STEP; left > 0 && !p->failed; left--) {
        struct cursor before = p->cursor;
        if (before.at >= p->length) {
            if (before.begun)
                end_line(p, &before, before.x);
            p->y += BOTTOM;
            p->laid_out = 1;
            return;
        }
        next_piece(p, &p->cursor, &got);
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
            p->area = p->tables[number(got.data)].around;
            p->aligned = p->tables[number(got.data)].around_aligned;
            p->indent = 0;
            break;
        }
    }
    if (p->failed && p->line_count && !p->stopped)
        stop_here(p);
}

/* ---- what is where ------------------------------------------------------ */

int html_height(const struct page *p)
{
    return p->y;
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
    int low = 0, high = p->line_count;
    while (high - low > 1) {
        int middle = (low + high) / 2;
        const struct line *l = line_at(p, middle);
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
    return line + 1 < p->line_count ? line_at(p, line + 1)->at : p->first.at;
}

int html_place(const struct page *p, int y)
{
    int i = line_with(p, -1, y);
    return i < 0 ? 0 : line_at(p, i)->at;
}

int html_top_of(const struct page *p, int place)
{
    int i = line_with(p, place, 0);
    if (i < 0 || (!p->laid_out && place >= p->first.at))
        return p->laid_out ? 0 : -1;
    return line_at(p, i)->y;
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
    struct spot s = { 0, -1, -1 };
    int i = line_with(p, -1, y);
    if (i < 0)
        return s;
    const struct line *l = line_at(p, i);
    int in_line = y >= l->y && y < l->y + l->height;
    /* Between two lines, the closer one. */
    if (i + 1 < p->line_count &&
        line_at(p, i + 1)->y - y < y - l->y - l->height)
        l = line_at(p, ++i);
    struct cursor c = line_start(l);
    struct piece got;
    int end = end_of(p, i), found = 0;
    while (c.at < end && c.x < p->width) {
        int at = c.at, inside;
        next_piece(p, &c, &got);
        if (got.code && !got.w)
            continue;
        if (!found || x >= got.x + got.w / 2)
            s.place = x >= got.x + got.w / 2 ? c.at : at;
        found = 1;
        inside = in_line && x >= got.x && x < got.x + got.w;
        if (!inside)
            continue;
        s.control = got.code == C_OBJECT
                    ? p->objects[number(got.data)].control : -1;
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
    struct cursor c = line_start(line_at(p, i));
    struct piece got;
    int start = -1, end = end_of(p, i);
    while (c.at < end) {
        int at = c.at;
        next_piece(p, &c, &got);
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
    int n = 0, lines = 0, new_cell = 0;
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
        for (; n && lines; lines--, n++)
            if (text)
                text[n] = '\n';
        lines = new_cell = 0;
        if (text)
            memcpy(text + n, s, (size_t)length);
        n += length;
    }
    return n;
}

/* ---- drawing ------------------------------------------------------------ */

/* Letters in one style, one after the other. */
struct run {
    const char *s;
    int n, x, style, link;
};

static void draw_run(const struct run *r, const struct line *l)
{
    int font = style_font(r->style), foot = l->y + l->above;
    int raised = r->style & RAISED ? 3 : r->style & LOWERED ? -2 : 0;
    int y = foot - fonts[font].foot - raised;
    int end = draw_styled(font, r->x, y, r->s, r->n,
                          (r->style & THICK ? BOLD : 0) |
                          (r->link ? UNDERLINED : 0));
    if (r->style & STRUCK)
        fill(r->x, foot - raised - 3, end - r->x - 1, 1, BLACK);
}

/* What a picture shows, and a button or something else to use. */
static void draw_object(const struct page *p, const struct piece *got,
                        int link, const struct line *l, const struct marks *m)
{
    const struct object *o = &p->objects[number(got->data)];
    const char *text = p->strings + o->text;
    int foot = l->y + l->above;
    if (o->control < 0) {
        int y = foot - picture.above + 1, w = got->w - 1;
        int h = picture.above + picture.below - 2;
        frame(got->x, y, w, h);
        draw_text_in(SMALL, got->x + 4, foot - 9, w - 7, text, BLACK, LEFT);
        if (link)                       /* a shadow, as on a button */
            fill(got->x + 1, y + h, w, 1, BLACK);
        if (link)
            fill(got->x + w, y + 1, 1, h, BLACK);
        return;
    }
    const struct control *k = &p->controls[o->control];
    const struct rect *r = &k->r;
    switch (k->kind) {
    case BUTTON:
        fill_round(r->x, r->y, r->w, r->h, 6, BLACK);
        fill_round(r->x + 1, r->y + 1, r->w - 2, r->h - 2, 5, WHITE);
        draw_text_in(SYSTEM, r->x + 4, foot - 12, r->w - 8, text, BLACK,
                     CENTER);
        break;
    case FIELD:
        frame(r->x, r->y, r->w, r->h);
        if (o->control != m->control) {
            struct rect in = { r->x + 3, r->y + 1, r->w - 6, r->h - 2 };
            struct rect before = clip_to(&in);
            draw_text(SMALL, in.x + 1, foot - 9, k->value, BLACK);
            clip_back(&before);
        }
        break;
    case BOX:
        frame(r->x, r->y, 9, 9);
        if (k->on) {
            draw_line(r->x + 1, r->y + 1, r->x + 7, r->y + 7, 1);
            draw_line(r->x + 7, r->y + 1, r->x + 1, r->y + 7, 1);
        }
        break;
    case CHOICE:
        fill_oval(r->x, r->y, 9, 9, BLACK);
        fill_oval(r->x + 1, r->y + 1, 7, 7, WHITE);
        if (k->on)
            fill_oval(r->x + 3, r->y + 3, 3, 3, BLACK);
        break;
    default:
        break;
    }
}

/* From one dot to another in a line, and how much that takes above and below
 * the foot of its letters. */
struct part {
    int from, to, above, below;
};

static void make_longer(struct part *part, const struct piece *got, int style)
{
    int font = style_font(style);
    if (!part->to)
        part->from = got->x;
    part->to = got->x + got->w;
    part->above = max(part->above, got->code ? picture.above
                                             : fonts[font].above);
    part->below = max(part->below, got->code ? picture.below
                                             : fonts[font].below);
}

/* A letter begins at its very first dot, so one more at the left. */
static void invert(const struct part *part, int y, int h)
{
    if (part->to)
        fill(part->from - 1, y, part->to - part->from + 1, h, INVERTED);
}

static void draw_line_of(const struct page *p, int i, const struct marks *m)
{
    const struct line *l = line_at(p, i);
    struct cursor c = line_start(l);
    struct run r = { 0, 0, 0, 0, 0 };
    struct piece got;
    struct part selected = { 0, 0, 0, 0 }, held = selected;
    int end = end_of(p, i), foot = l->y + l->above;
    /* Any number of spaces can go on outside of the window. */
    while (c.at < end && c.x < p->width) {
        const char *s = (const char *)contents_at(p, c.at);
        int at = c.at;
        next_piece(p, &c, &got);
        int link = is_link(p, c.link) ? c.link : 0;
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
    }
    /* The space between two lines isn't to be seen. */
    while (r.n && r.s[r.n - 1] == ' ')
        r.n--;
    draw_run(&r, l);
    invert(&selected, l->y, l->height);
    /* The line below "gypy" is further down than others. */
    invert(&held, foot - held.above, held.above + held.below + 1);
}

void html_draw(const struct page *p, int top, int bottom,
               const struct marks *m)
{
    int i = max(line_with(p, -1, top - OVER), 0);
    for (; i < p->line_count && line_at(p, i)->y < bottom + OVER; i++) {
        const struct line *l = line_at(p, i);
        if (is_seen(0, l->y - OVER, p->width, l->height + 2 * OVER))
            draw_line_of(p, i, m);
    }
}
