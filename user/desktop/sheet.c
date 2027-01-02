#include "desktop.h"
#include "paper.h"
#include "print.h"
#include "sheet.h"

/* Sheet: numbers, texts and formulas in cells. What they are and how they
 * change is in cells.c and formula.c, and their files are in table.c. */

#define LINE     14             /* a row, with the grey line below it */
#define SIDE     30             /* the numbers of the rows, with the line beside
                                 * them */
#define USUAL    64             /* a column, if nobody has said how wide */
#define PAD      4              /* free dots at both sides of a cell */
#define BAR      16             /* the header is so much wider than the rest */
#define TOP      23             /* the line above, with the one below it */
#define NAME_W   40
#define HEADER   (TOP + LINE)   /* and the letters of the columns */
#define WIDTH    (SIDE + 6 * USUAL)
#define HEIGHT   (16 * LINE)
#define AT_ONCE  30000          /* steps that nobody notices, see
                                 * sheet_calculate, */
#define SLICE    1500           /* and while other things go on */

/* What is done with the line above. */
enum doing { NOTHING_ELSE, TYPING, CHANGING };

struct table {
    struct paper paper;
    struct sheet *cells;
    int is_csv;                 /* the file that is written */
    /* What is selected goes from the current cell to another one. Whole columns
     * go to the last row, and whole rows to the last column. */
    int row, column, to_row, to_column;
    int first;                  /* the column where the first Tab was pressed,
                                 * or -1: there the next row begins */
    enum doing doing;
    struct field field;
    /* While a formula is typed, a click puts the name of a cell into the line
     * here, and another one in the place of it. */
    int name_from, name_to;     /* the same if there is none */
    struct area meant;          /* from where to where: top can be below
                                 * bottom */
    int knows;                  /* that a .csv has no formulas */
    char says[80];              /* at the right end of the line */
    char plain_name[256];       /* without an ending, for paper */
    char text[CONTENT_SIZE];    /* the contents of some cell, for a moment */
};

/* ---- where things are --------------------------------------------------- */

static struct table *table_of(const struct window *w)
{
    return w->data;
}

static int width_of(const struct table *t, int column)
{
    int width = t->cells->widths[column];
    return width ? width : USUAL;
}

static int column_x(const struct table *t, int column)
{
    int x = SIDE;
    for (int i = 0; i < column; i++)
        x += width_of(t, i);
    return x;
}

/* The one there, and in *left where it begins. */
static int column_at(const struct table *t, int x, int *left)
{
    int i = 0, at = SIDE;
    for (; i < COLUMNS - 1 && x >= at + width_of(t, i); i++)
        at += width_of(t, i);
    if (left)
        *left = at;
    return i;
}

static int row_at(int y)
{
    return limit(y < 0 ? 0 : y / LINE, 0, ROWS - 1);
}

static struct area between(int row, int column, int to_row, int to_column)
{
    return (struct area){ min(row, to_row), min(column, to_column),
                          max(row, to_row), max(column, to_column) };
}

static struct area selected(const struct table *t)
{
    return between(t->row, t->column, t->to_row, t->to_column);
}

static struct area meant(const struct table *t)
{
    return between(t->meant.top, t->meant.left, t->meant.bottom,
                   t->meant.right);
}

static int has_name(const struct table *t)
{
    return t->name_from < t->name_to;
}

static int is_one(const struct area *a)
{
    return a->top == a->bottom && a->left == a->right;
}

/* On the sheet, without the lines at its left and above it. */
static struct rect place_of(const struct table *t, const struct area *a)
{
    int x = column_x(t, a->left);
    return (struct rect){ x, a->top * LINE, column_x(t, a->right + 1) - x,
                          (a->bottom - a->top + 1) * LINE };
}

static struct rect line_place(const struct window *w)
{
    return (struct rect){ NAME_W + 4, 3, w->w + BAR - NAME_W - 8, TOP - 7 };
}

/* What the current cell contains, for the line above. */
static const char *content_of(struct table *t)
{
    const struct cell *c = sheet_cell(t->cells, t->row, t->column);
    struct cell value = c ? *c : (struct cell){ .kind = EMPTY };
    if (value.kind == NUMBER && (value.look & NUMBER_LOOK) == PERCENTS)
        value.kind = PERCENT;           /* as it is typed there: see take */
    cell_content(&value, t->text);
    return t->text;
}

/* The same as on the clipboard, with formulas and looks, as long as nobody has
 * put something else there. What is cut stays where it is until it is pasted,
 * with dashes around it. */
static struct copied copied;
static unsigned copied_number;
static struct window *cut_window;

static int is_cut(const struct table *t)
{
    return copied.cut_from == t->cells && copied.state == sheet_state(t->cells);
}

/* ---- drawing ------------------------------------------------------------ */

static int is_bold(const struct cell *c)
{
    return c->look & IS_BOLD ? BOLD : 0;
}

/* With the free dot after it, as in text.c. */
static int wide(const char *s, int bold)
{
    return text_width(SMALL, s) + (bold ? utf8_count(s) : 0);
}

/* What a cell shows, in no more than so many dots. A number loses digits, but
 * never any in front of the point. */
static const char *fitting(const struct cell *c, int room,
                           char buffer[DOUBLE_TEXT])
{
    const char *s;
    int n = 0;
    for (int digits = MOST_DIGITS; digits > 1; digits--) {
        s = cell_shown(c, buffer, digits);
        if (c->shows == TEXT || wide(s, is_bold(c)) <= room)
            return s;
    }
    for (; (n + 1) * char_width(SMALL, '#') <= room; n++)
        buffer[n] = '#';
    buffer[n] = '\0';
    return buffer;
}

/* A row from this column on, which begins at x. A text goes on over the next
 * cells if they are empty, so the first one can have come from further left. */
static void draw_cells_of(const struct table *t, int row, int y, int column,
                          int x, int right)
{
    const struct sheet *s = t->cells;
    struct area before = { row, 0, row, column - 1 };
    const struct cell *c, *last = 0;
    char buffer[DOUBLE_TEXT];
    int at = 0, from = column;
    for (; column > 0 && (c = sheet_next(s, &before, &row, &at)); at++) {
        if (c->shows != EMPTY) {
            last = c;
            from = at;
        }
    }
    row = before.top;
    for (int i = from; last && last->shows == TEXT && i < column; i++)
        x -= width_of(t, i);
    if (last && last->shows == TEXT)
        column = from;

    for (; column < COLUMNS && x < right; column++) {
        int width = width_of(t, column), all, next = column + 1;
        int room = width - 1 - 2 * PAD + 1;     /* with that free dot */
        c = sheet_cell(s, row, column);
        if (c && c->shows != EMPTY) {
            const char *text = fitting(c, room, buffer);
            int bold = is_bold(c), to = x + PAD;
            all = wide(text, bold);
            for (; c->shows == TEXT && all > room && next < COLUMNS &&
                   x + width < right; next++) {
                const struct cell *other = sheet_cell(s, row, next);
                if (other && other->shows != EMPTY)
                    break;
                room += width_of(t, next);
                width += width_of(t, next);
            }
            if (c->shows == NUMBER || c->shows == PERCENT)
                to += room - all;
            else if (c->shows != TEXT)
                to += (room - all) / 2;
            struct rect r = { x, y, width - 1, LINE - 1 };
            struct rect old = clip_to(&r);
            if (next > column + 1)
                fill(x, y, min(all + PAD, width - 1), LINE - 1, WHITE);
            /* Hundreds of letters that nobody sees would take their time. */
            draw_styled(SMALL, to, y + 1, text,
                        bytes_that_fit(SMALL, text, (int)strlen(text),
                                       width + 16), bold);
            clip_back(&old);
        }
        for (; column < next - 1; column++)
            x += width_of(t, column);
        x += width_of(t, column);
    }
}

/* The grey lines at the right of each column and below each row. */
static void draw_grid(const struct table *t, int x, int y, int column,
                      int right, int rows)
{
    int start = x;
    for (; column < COLUMNS && x < right; column++) {
        x += width_of(t, column);
        fill(x - 1, y, 1, rows * LINE, GREY);
    }
    for (int i = 1; i <= rows; i++)
        fill(start, y + i * LINE - 1, x - start, 1, GREY);
}

/* A frame two dots wide, which takes the place of the lines around a cell. */
static void draw_around(const struct rect *r, int color)
{
    draw_box(r->x - 1, r->y - 1, r->w + 1, r->h + 1, 2, color);
}

/* The same in dashes, for what a formula points at. A pattern would not do:
 * where its dashes are depends on the place. */
static void draw_dashes(const struct rect *r)
{
    int x = r->x - 1, y = r->y - 1, w = r->w + 1, h = r->h + 1;
    draw_around(r, WHITE);
    for (int at = 0; at < w; at += 8) {
        fill(x + at, y, min(w - at, 4), 2, BLACK);
        fill(x + at, y + h - 2, min(w - at, 4), 2, BLACK);
    }
    for (int at = 0; at < h; at += 8) {
        fill(x, y + at, 2, min(h - at, 4), BLACK);
        fill(x + w - 2, y + at, 2, min(h - at, 4), BLACK);
    }
}

/* What is typed is also in the cell, and over others if it needs them. */
static void draw_typed(const struct window *w, const struct table *t,
                       struct rect r)
{
    const struct field *f = &t->field;
    int all = text_width(SMALL, f->text), right = w->across + w->w;
    int caret_x = bytes_width(SMALL, f->text, f->to);
    r.w = limit(all + 2 * PAD, r.w, max(right - r.x, r.w));
    /* The end, or where the caret is. */
    int hidden = limit(caret_x - r.w + 2 * PAD, 0, max(all - r.w + 2 * PAD, 0));
    struct rect inside = { r.x, r.y, r.w - 1, r.h - 1 }, old = clip_to(&inside);
    fill(r.x, r.y, r.w, r.h, WHITE);
    draw_text(SMALL, r.x + PAD - hidden, r.y + 1, f->text, BLACK);
    clip_back(&old);
    draw_around(&r, BLACK);
}

static void draw(struct window *w)
{
    const struct table *t = table_of(w);
    struct area a = selected(t);
    struct area one = { t->row, t->column, t->row, t->column };
    struct rect all = place_of(t, &a), current = place_of(t, &one);
    int first = w->scroll / LINE, rows = w->h / LINE, x;
    int column = column_at(t, w->across + SIDE, &x);
    struct rect r = { w->across + SIDE - 1, w->scroll, w->w - SIDE + 1, w->h };
    struct rect before = clip_to(&r);

    rows = min(rows, ROWS - first);
    draw_grid(t, x, first * LINE, column, w->across + w->w, rows);
    for (int i = first; i < first + rows; i++)
        if (is_seen(0, i * LINE, w->across + w->w, LINE))
            draw_cells_of(t, i, i * LINE, column, x, w->across + w->w);
    if (!is_one(&a)) {
        fill(all.x, all.y, all.w, all.h, INVERTED);
        fill(current.x, current.y, current.w, current.h, INVERTED);
    }
    if (has_name(t)) {
        struct area there = meant(t);
        r = place_of(t, &there);
        draw_dashes(&r);
    } else if (is_cut(t)) {
        r = place_of(t, &copied.cut);
        draw_dashes(&r);
    }
    if (t->doing)
        draw_typed(w, t, current);
    else
        draw_around(&current, BLACK);
    clip_back(&before);

    fill(w->across, w->scroll, SIDE - 1, w->h, WHITE);
    fill(w->across + SIDE - 1, w->scroll, 1, w->h, BLACK);
    for (int i = first; i < first + rows; i++) {
        char number[8];
        int y = i * LINE, on = i >= a.top && i <= a.bottom;
        snprintf(number, sizeof(number), "%d", i + 1);
        draw_styled(SMALL, w->across + SIDE - 3 - wide(number, on), y + 1,
                    number, (int)strlen(number), on ? BOLD : 0);
        fill(w->across, y + LINE - 1, SIDE - 1, 1, GREY);
    }
}

static void draw_header(struct window *w, int width)
{
    struct table *t = table_of(w);
    struct area a = selected(t);
    struct rect r = line_place(w);
    char name[8];
    int y = r.y + (r.h - SMALL_HEIGHT) / 2, x, room = r.w;
    int column = column_at(t, w->across + SIDE, &x);
    cell_name(name, t->row, t->column);
    draw_text_in(SMALL, 0, y, NAME_W - 1, name, BLACK, CENTER);
    fill(NAME_W - 1, 0, 1, TOP, BLACK);
    fill(0, TOP - 1, width, 1, BLACK);
    if (t->doing) {
        field_draw(w, &t->field);
    } else {
        if (*t->says) {
            draw_text_in(SMALL, r.x, y, r.w, t->says, BLACK, RIGHT);
            room -= text_width(SMALL, t->says) + 12;
        }
        if (room > 20)
            draw_text_in(SMALL, r.x + 1, y, room, content_of(t), BLACK, LEFT);
    }

    fill(0, HEADER - 1, width, 1, BLACK);
    fill(SIDE - 1, TOP, 1, LINE, BLACK);
    r = (struct rect){ SIDE, TOP, w->w - SIDE, LINE - 1 };
    struct rect before = clip_to(&r);
    for (x -= w->across; column < COLUMNS && x < w->w; column++) {
        int on = column >= a.left && column <= a.right;
        int all = width_of(t, column);
        column_name(name, column);
        draw_styled(SMALL, x + (all - wide(name, on)) / 2, TOP + 1, name,
                    (int)strlen(name), on ? BOLD : 0);
        x += all;
        fill(x - 1, TOP, 1, LINE, GREY);
    }
    clip_back(&before);
}

/* ---- what has to be drawn again ----------------------------------------- */

static void redraw_line(struct window *w)
{
    struct rect r = { 0, 0, w->w + BAR, TOP - 1 };
    redraw_header(w, &r);
}

/* With the frame, which goes one dot further. */
static void redraw_area(struct window *w, const struct area *a)
{
    struct rect r = place_of(table_of(w), a);
    redraw_part(w, r.x - 1, r.y - 1, r.w + 1, r.h + 1);
}

/* What is typed goes on to the right. */
static void redraw_typed(struct window *w)
{
    const struct table *t = table_of(w);
    int x = column_x(t, t->column);
    redraw_line(w);
    redraw_part(w, x - 1, t->row * LINE - 1, w->across + w->w - x + 1,
                LINE + 1);
}

/* It was only copied. */
static void forget_cut(void)
{
    if (copied.cut_from)
        redraw(cut_window);
    copied.cut_from = 0;
}

/* ---- results ------------------------------------------------------------ */

static const char *const reasons[] = {
    "This divides by 0.", "This needs a number.",
    "A cell that this needs is gone.", "This has a name that nobody knows.",
    "This has no result.", "Here a cell needs itself.",
    "There isn't enough memory for this text."
};

/* What the line says at its right end about what is selected. */
static void look_at_selected(struct window *w)
{
    struct table *t = table_of(w);
    struct area a = selected(t);
    const struct cell *c = sheet_cell(t->cells, t->row, t->column);
    struct cell sum = { .shows = NUMBER }, average = sum;
    char old[sizeof(t->says)], name[8], first[DOUBLE_TEXT], second[DOUBLE_TEXT];
    int row = a.top, column = a.left, count = 0;
    memcpy(old, t->says, sizeof(old));
    *t->says = '\0';
    if (!sheet_is_right(t->cells)) {    /* what the cells show is from before */
        snprintf(t->says, sizeof(t->says), "Calculating");
    } else if (c && c->shows == MISTAKE && is_one(&a)) {
        int blamed = c->number != LOOP &&
                     formula_blames(t->cells, c, &row, &column);
        cell_name(name, row, column);
        snprintf(t->says, sizeof(t->says), blamed ? "There is a mistake in %s."
                                                  : "%s",
                 blamed ? name : reasons[(int)c->number]);
    } else if (!is_one(&a)) {
        sum.number = sheet_sum(t->cells, &a, &count);
        average.number = sum.number / count;
        if (count > 1)
            snprintf(t->says, sizeof(t->says), "Sum %s, average %s",
                     cell_shown(&sum, first, MOST_DIGITS),
                     cell_shown(&average, second, 8));
    }
    if (strcmp(old, t->says) != 0)
        redraw_line(w);
}

static void show_news(struct window *w)
{
    struct table *t = table_of(w);
    if (t->cells->news) {
        t->cells->news = 0;
        redraw_part(w, w->across, w->scroll, w->w, w->h);
    }
    look_at_selected(w);
}

static unsigned run(struct window *w)
{
    struct sheet *s = table_of(w)->cells;
    if (sheet_is_right(s))
        return FOREVER;
    if (!sheet_calculate(s, SLICE))
        return 0;
    show_news(w);
    return FOREVER;
}

/* For what needs all results. 0 if somebody doesn't want to wait for them. */
static int all_right(struct window *w)
{
    struct table *t = table_of(w);
    int go_on = 1, done = sheet_calculate(t->cells, AT_ONCE);
    if (!done) {
        work_begins(SHEET_FILE, "Calculating", 0);
        while (!done && go_on) {
            done = sheet_calculate(t->cells, SLICE);
            go_on = work_goes_on(t->paper.name, 0);
        }
        work_ends();
    }
    show_news(w);
    return done;
}

/* ---- the current cell, and what is selected ----------------------------- */

/* How large the sheet is for the bars: what is used or selected, and one window
 * more. */
static void arrange(struct window *w)
{
    const struct table *t = table_of(w);
    struct area used = sheet_used(t->cells), a = selected(t);
    int rows = w->h / LINE, width = w->w - SIDE;
    int last = WHOLE_COLUMNS(&a) ? 0 : a.bottom;
    int right = WHOLE_ROWS(&a) ? 0 : a.right;
    last = max(max(last, used.bottom) + 1, rows) + rows;
    right = column_x(t, max(right, used.right) + 1);
    right = max(right, w->w) + width;
    set_total(w, min(last, ROWS) * LINE);
    set_wide(w, min(right, column_x(t, COLUMNS)));
}

static int stop(struct window *w, int x, int way)
{
    const struct table *t = table_of(w);
    int left, column = column_at(t, x + SIDE, &left);
    if (way > 0 && left < x + SIDE && column < COLUMNS - 1)
        left += width_of(t, column);
    return left - SIDE;
}

static void show_cell(struct window *w, int row, int column)
{
    const struct table *t = table_of(w);
    int left = column_x(t, column), right = left + width_of(t, column);
    scroll_into_view(w, row * LINE, LINE);
    if (left - SIDE < w->across)
        scroll_sideways(w, left - SIDE);
    else if (right > w->across + w->w)
        scroll_sideways(w, min(stop(w, right - w->w, 1), left - SIDE));
}

/* The current cell, and the other end of what is selected. */
static void select(struct window *w, int row, int column, int to_row,
                   int to_column)
{
    struct table *t = table_of(w);
    struct area old = selected(t), new = between(row, column, to_row,
                                                 to_column);
    struct rect letters = { 0, TOP, w->w, LINE - 1 };
    redraw_area(w, &old);
    redraw_area(w, &new);
    redraw_part(w, w->across, w->scroll, SIDE, w->h);
    redraw_header(w, &letters);
    redraw_line(w);
    t->row = row;
    t->column = column;
    t->to_row = to_row;
    t->to_column = to_column;
    t->cells->selected = (struct area){ row, column, to_row, to_column };
    arrange(w);
    look_at_selected(w);
}

/* One of its ends. All of a column or a row is as good as what can be seen of
 * it. */
static void show_selected(struct window *w, int row, int column)
{
    const struct table *t = table_of(w);
    struct area a = selected(t);
    show_cell(w, WHOLE_COLUMNS(&a) ? w->scroll / LINE : row,
              WHOLE_ROWS(&a) ? column_at(t, w->across + SIDE, 0) : column);
}

static void go_to(struct window *w, int row, int column, int extend)
{
    const struct table *t = table_of(w);
    row = limit(row, 0, ROWS - 1);
    column = limit(column, 0, COLUMNS - 1);
    if (extend)
        select(w, t->row, t->column, row, column);
    else
        select(w, row, column, row, column);
    show_selected(w, row, column);
}

/* ---- changes ------------------------------------------------------------ */

static void no_memory_for_this(void)
{
    ask(CAUTION, "There isn't enough memory for this.", "OK");
}

/* Something is different now, or if it isn't ok, there wasn't enough memory for
 * that. */
static int changed(struct window *w, int ok)
{
    struct table *t = table_of(w);
    if (!ok) {
        no_memory_for_this();
        return 0;
    }
    sheet_calculate(t->cells, AT_ONCE);
    t->cells->news = 0;
    arrange(w);
    look_at_selected(w);
    redraw(w);
    paper_title(&t->paper);
    return 1;
}


/* Begin with this text in the line above. */
static void start_typing(struct window *w, enum doing how, const char *text)
{
    struct table *t = table_of(w);
    struct rect r = line_place(w);
    field_init(&t->field, SMALL, &r, text, TYPED_SIZE);
    t->field.in_header = 1;
    t->field.from = t->field.to;
    t->name_from = t->name_to = 0;
    t->doing = how;
    show_cell(w, t->row, t->column);
    caret_now();
    redraw(w);
}

static void stop_typing(struct window *w)
{
    struct table *t = table_of(w);
    t->doing = NOTHING_ELSE;
    t->name_from = t->name_to = 0;
    redraw(w);
    paper_title(&t->paper);
}

/* Put what has been typed into the cell. 0 if there is a mistake in it: then it
 * stays in the line, with the caret there. */
static int take(struct window *w)
{
    struct table *t = table_of(w);
    struct field *f = &t->field;
    struct problem wrong;
    struct cell c;
    if (!t->doing)
        return 1;
    if (strcmp(f->text, content_of(t)) == 0) {
        stop_typing(w);
        return 1;
    }
    int done = cell_read(t->cells, &c, f->text, TYPED, &wrong);
    if (done < 0) {
        f->from = f->to = wrong.at;
        field_put(f, "");
        show_cell(w, t->row, t->column);
        keep_in_sight = (struct rect){ w->x, w->y - HEADER, w->w, HEADER };
        f->stays = 1;
        ask(CAUTION, wrong.text, "OK");
        f->stays = keep_in_sight.h = 0;
        caret_now();
        redraw_typed(w);
        return 0;
    }
    c.look = (unsigned char)sheet_look(t->cells, t->row, t->column);
    if (done && c.kind == NUMBER && (c.look & NUMBER_LOOK) == PERCENTS) {
        c.kind = c.shows = PERCENT;     /* 5 is 5% there, and not 500% */
        c.number /= 100;
    }
    if (!done || !sheet_put(t->cells, t->row, t->column, &c)) {
        no_memory_for_this();
        return 0;
    }
    stop_typing(w);
    return changed(w, 1);
}

/* ---- names of cells in a formula ---------------------------------------- */

/* Would the name of a cell make sense at the caret? */
static int wants_name(const struct table *t)
{
    const struct field *f = &t->field;
    int at = f->to, in_text = 0;
    if (!t->doing || *f->text != '=' || f->from != f->to)
        return 0;
    if (has_name(t))
        return 1;
    for (int i = 0; i < at; i++)
        in_text ^= f->text[i] == '"';
    if (in_text)
        return 0;
    while (at > 0 && f->text[at - 1] == ' ')
        at--;
    return at > 0 && strchr("=(+-*/^&<>;,:", f->text[at - 1]) != 0;
}

/* What was pointed at is now as good as typed. */
static void leave_name(struct window *w)
{
    struct table *t = table_of(w);
    struct area a = meant(t);
    if (has_name(t))
        redraw_area(w, &a);
    t->name_from = t->name_to = 0;
}

static void put_name(struct window *w, struct area from_to)
{
    struct table *t = table_of(w);
    struct field *f = &t->field;
    struct area old = meant(t), new;
    char name[20], last[8];
    if (has_name(t)) {
        f->from = t->name_from;
        f->to = t->name_to;
    }
    t->meant = from_to;
    new = meant(t);
    cell_name(name, new.top, new.left);
    cell_name(last, new.bottom, new.right);
    if (!is_one(&new))
        snprintf(name + strlen(name), 10, ":%s", last);
    t->name_from = min(f->from, f->to);
    field_put(f, name);
    t->name_to = f->to;
    redraw_area(w, &old);
    redraw_area(w, &new);
    redraw_typed(w);
    caret_now();
}

/* ---- the mouse ---------------------------------------------------------- */

/* Select from a place on, or if a formula wants a name, point at it. In whole
 * rows or columns, only the other coordinate counts. */
static void drag(struct window *w, int row, int column, int whole_rows,
                 int whole_columns, int mods)
{
    struct table *t = table_of(w);
    int pointing = wants_name(t), held = 1, x, y;
    int from_row = row, from_column = column;
    if (mods & MOD_SHIFT && !pointing) {
        from_row = t->row;
        from_column = t->column;
    }
    for (;;) {
        struct area a = { from_row, from_column, row, column };
        if (whole_rows) {
            a.left = 0;
            a.right = COLUMNS - 1;
        }
        if (whole_columns) {
            a.top = 0;
            a.bottom = ROWS - 1;
        }
        if (pointing)
            put_name(w, a);
        else
            select(w, whole_columns ? 0 : from_row,
                   whole_rows ? 0 : from_column,
                   whole_columns ? ROWS - 1 : row,
                   whole_rows ? COLUMNS - 1 : column);
        if (!held)
            break;
        held = mouse_held(w, &x, &y);   /* where it was let go counts, too */
        /* Out of the window there is more, and also at the end of the
         * screen. */
        int right = min(w->w, SCREEN_W - 1 - w->x);
        int below = min(w->h, SCREEN_H - 1 - w->y);
        if (held && !whole_columns && y < w->scroll)
            scroll_to(w, w->scroll - LINE);
        else if (held && !whole_columns && y >= w->scroll + below)
            scroll_to(w, w->scroll + LINE);
        if (held && !whole_rows && x < w->across + SIDE)
            scroll_sideways(w, stop(w, w->across - 1, -1));
        else if (held && !whole_rows && x >= w->across + right)
            scroll_sideways(w, stop(w, w->across + 1, 1));
        y = limit(y, w->scroll, w->scroll + w->h - 1);
        x = limit(x, w->across + SIDE, w->across + w->w - 1);
        row = row_at(y);
        column = column_at(t, x, 0);
    }
}

/* Before something else is selected: what has been typed is ready, unless a
 * name is wanted. */
static int may_select(struct window *w)
{
    struct table *t = table_of(w);
    t->first = -1;
    return wants_name(t) || take(w);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct table *t = table_of(w);
    int side = x < w->across + SIDE, row = row_at(y);
    int column = column_at(t, x, 0);
    int again = clicks == 2 && !t->doing && row == t->row &&
                column == t->column;
    if (!may_select(w))
        return;
    drag(w, row, side ? 0 : column, side, 0, mods);
    struct area a = selected(t);
    if (again && !side && is_one(&a))
        start_typing(w, CHANGING, content_of(t));
}

/* The column whose right end is there, or -1. */
static int border_at(const struct window *w, int x, int y)
{
    const struct table *t = table_of(w);
    int left, column;
    if (y < TOP || x < SIDE + 3 || x >= w->w)
        return -1;
    column = column_at(t, x += w->across, &left);
    if (x < left + 3 && column > 0)
        return column - 1;
    return x >= left + width_of(t, column) - 3 ? column : -1;
}

static int fitting_width(const struct table *t, int column)
{
    struct area a = { 0, column, ROWS - 1, column };
    char buffer[DOUBLE_TEXT];
    int row = 0, most = 0;
    for (const struct cell *c; (c = sheet_next(t->cells, &a, &row, &column));
         column++)
        most = max(most, wide(cell_shown(c, buffer, MOST_DIGITS), is_bold(c)));
    return most ? limit(most + 2 * PAD, WIDTH_LEAST, WIDTH_MOST) : 0;
}

/* Another width for a column, or for all that are selected if it is one of
 * them: as the mouse says, or with two clicks as its contents need it. */
static void change_width(struct window *w, int column, int x, int clicks)
{
    struct table *t = table_of(w);
    struct area a = selected(t);
    unsigned short widths[COLUMNS], *now = &t->cells->widths[column];
    int old = *now, start = width_of(t, column), held = clicks == 1, y, to;
    if (!WHOLE_COLUMNS(&a) || column < a.left || column > a.right)
        a.left = a.right = column;
    x += w->across;
    while (held) {
        held = mouse_held(w, &to, &y);  /* where it was let go counts, too */
        int new = limit(start + to - x, WIDTH_LEAST, WIDTH_MOST);
        if (new != width_of(t, column)) {
            *now = (unsigned short)new;
            redraw(w);
        }
    }
    memcpy(widths, t->cells->widths, sizeof(widths));
    for (int i = a.left; i <= a.right; i++)
        if (clicks > 1 || *now != old)
            widths[i] = (unsigned short)(clicks > 1 ? fitting_width(t, i)
                                                    : *now);
    *now = (unsigned short)old;
    changed(w, sheet_set_widths(t->cells, widths));
}

static void select_all(struct window *w)
{
    struct area used = sheet_used(table_of(w)->cells);
    table_of(w)->first = -1;
    select(w, 0, 0, max(used.bottom, 0), max(used.right, 0));
}

static void click_header(struct window *w, int x, int y, int clicks, int mods)
{
    struct table *t = table_of(w);
    struct rect r = line_place(w);
    int border = border_at(w, x, y);
    if (inside(&r, x, y)) {
        if (!t->doing)
            start_typing(w, CHANGING, content_of(t));
        t->doing = CHANGING;
        leave_name(w);
        field_click(w, &t->field, x, clicks, mods);
        redraw_typed(w);
    } else if (border >= 0) {
        if (take(w))
            change_width(w, border, x, clicks);
    } else if (y >= TOP && x < SIDE) {
        if (take(w))
            select_all(w);
    } else if (y >= TOP && x < w->w && may_select(w)) {
        drag(w, 0, column_at(t, x + w->across, 0), 0, 1, mods);
    }
}

static int pointer(struct window *w, int x, int y)
{
    (void)y;
    return x < w->across + SIDE ? ARROW : CROSS;
}

static int pointer_header(struct window *w, int x, int y)
{
    struct rect r = line_place(w);
    return inside(&r, x, y) ? BEAM : border_at(w, x, y) >= 0 ? WIDEN : ARROW;
}

/* ---- keys --------------------------------------------------------------- */

/* Where an arrow or the like leads to. 0 if this key is something else. */
static int follow_key(const struct window *w, int key, int mods, int *row,
                      int *column)
{
    const struct sheet *s = table_of(w)->cells;
    struct area used = sheet_used(s), line = { *row, 0, *row, COLUMNS - 1 };
    int page = max(w->h / LINE - 1, 1), at = 0, y = *row, end = 0;
    for (const struct cell *c; (c = sheet_next(s, &line, &y, &at)); at++)
        end = c->kind == EMPTY ? end : at;
    switch (key) {
    case KEY_UP:        --*row; break;
    case KEY_DOWN:      ++*row; break;
    case KEY_LEFT:      --*column; break;
    case KEY_RIGHT:     ++*column; break;
    case KEY_PAGE_UP:   *row -= page; break;
    case KEY_PAGE_DOWN: *row += page; break;
    case KEY_HOME:
        *column = 0;
        *row = mods & MOD_CTRL ? 0 : *row;
        break;
    case KEY_END:
        *column = mods & MOD_CTRL ? max(used.right, 0) : end;
        *row = mods & MOD_CTRL ? max(used.bottom, 0) : *row;
        break;
    default:
        return 0;
    }
    *row = limit(*row, 0, ROWS - 1);
    *column = limit(*column, 0, COLUMNS - 1);
    return 1;
}

/* Enter goes down, and after some cells in a row to the one below the first of
 * them. Tab goes to the right, and both with Shift the other way. */
static void go_on(struct window *w, int key, int mods)
{
    struct table *t = table_of(w);
    int step = mods & MOD_SHIFT ? -1 : 1, first = t->first;
    if (key == '\t') {
        t->first = min(first < 0 ? t->column : first, t->column + step);
        go_to(w, t->row, t->column + step, 0);
    } else {
        t->first = -1;
        go_to(w, t->row + step, first < 0 ? t->column : first, 0);
    }
}

/* Point at a cell with the arrows, from the current one on. */
static void point(struct window *w, int key, int mods)
{
    const struct table *t = table_of(w);
    struct area a = { t->row, t->column, t->row, t->column };
    if (has_name(t))
        a = t->meant;
    follow_key(w, key, mods, &a.bottom, &a.right);
    if (!(mods & MOD_SHIFT)) {
        a.top = a.bottom;
        a.left = a.right;
    }
    put_name(w, a);
    show_cell(w, a.bottom, a.right);
}

static void key(struct window *w, int key, const struct event *e)
{
    struct table *t = table_of(w);
    int arrow = key >= KEY_UP && key <= KEY_LEFT;
    /* These never stay in the line. */
    int leaves = key == KEY_UP || key == KEY_DOWN || key == KEY_PAGE_UP ||
                 key == KEY_PAGE_DOWN || (arrow && t->doing == TYPING);
    int row = t->to_row, column = t->to_column, extend = e->mods & MOD_SHIFT;
    if (arrow && t->doing == TYPING && wants_name(t)) {
        point(w, key, e->mods);
    } else if (key == '\n' && !t->doing && *content_of(t)) {
        start_typing(w, CHANGING, content_of(t));
    } else if (key == '\n' || key == '\t') {
        if (take(w))
            go_on(w, key, e->mods);
    } else if (key == 27) {
        t->doing ? stop_typing(w) : forget_cut();
    } else if (t->doing && !leaves) {
        /* Who goes back in it wants to change something. */
        if (key == KEY_HOME || key == KEY_END)
            t->doing = CHANGING;
        if (field_key(&t->field, key, e)) {
            leave_name(w);
            redraw_typed(w);
            paper_title(&t->paper);
        }
    } else if (follow_key(w, key, e->mods, &row, &column)) {
        if (!take(w))
            return;
        t->first = -1;
        if (!extend) {
            row = t->row;
            column = t->column;
            follow_key(w, key, e->mods, &row, &column);
        }
        int old = w->scroll, page = w->h - LINE;
        go_to(w, row, column, extend);
        if (key == KEY_PAGE_UP || key == KEY_PAGE_DOWN) {
            scroll_to(w, key == KEY_PAGE_UP ? old - page : old + page);
            show_cell(w, row, column);
        }
    } else if (key == '\b' || key == KEY_DELETE) {
        struct area a = selected(t);
        changed(w, sheet_clear(t->cells, &a));
    } else if (key >= ' ' && key < KEY_UP) {
        start_typing(w, TYPING, e->key);
        paper_title(&t->paper);
    }
}

/* ---- the menu ----------------------------------------------------------- */

enum { INSERT_ROWS, INSERT_COLUMNS, DELETE_ROWS, DELETE_COLUMNS, FILL_DOWN = 5,
       FILL_RIGHT, SORT_UP = 8, SORT_DOWN, FIRST_LOOK = 11,
       BOLD_LETTERS = 15 };
static const struct own_item items[] = {
    { "Insert Rows", 0 }, { "Insert Columns", 0 }, { "Delete Rows", 0 },
    { "Delete Columns", 0 }, { 0, 0 },
    { "Fill Down", 'D' }, { "Fill Right", 'R' }, { 0, 0 },
    { "Sort Upwards", 0 }, { "Sort Downwards", 0 }, { 0, 0 },
    { "As Typed", 0 }, { "1234", 0 }, { "1234.50", 0 }, { "12%", 0 },
    { "Bold", 'B' },
};
#define ITEMS (int)(sizeof(items) / sizeof(items[0]))

static int menu(struct window *w, int row, struct own_item *item)
{
    (void)w;
    *item = items[row];
    return ITEMS;
}

/* Is a letter in this row of an area bold, or is there a number, or anything?
 * There are rows above and below it, but none above the first one. */
enum { ANYTHING = 1, A_NUMBER = 2, A_BOLD_ONE = 4 };
static int what_is_in(const struct table *t, struct area a, int row)
{
    const struct cell *c;
    int column = a.left, found = 0;
    a.top = a.bottom = row;
    for (; row >= 0 && (c = sheet_next(t->cells, &a, &row, &column)); column++)
        if (c->shows != EMPTY)
            found |= ANYTHING | (is_bold(c) ? A_BOLD_ONE : 0) |
                     (c->shows == NUMBER || c->shows == PERCENT ? A_NUMBER : 0);
    return found;
}

/*
 * With only one cell selected, that is all around it up to an empty row. A
 * heading stays where it is: a first row that is bold, or has no numbers, when
 * the next one is different. So does a last one that is bold. As long as it is
 * only one column, its rows are sorted with all that is in them: nobody wants
 * names beside the numbers of others.
 */
static struct area what_to_sort(const struct table *t)
{
    struct area a = selected(t);
    int only_one = is_one(&a);
    if (a.left == a.right) {
        a.left = 0;
        a.right = COLUMNS - 1;
    }
    a.bottom = min(a.bottom, sheet_used(t->cells).bottom);
    if (only_one && !what_is_in(t, a, a.bottom))
        a.bottom--;                     /* it belongs to what is above it */
    while (only_one && what_is_in(t, a, a.top - 1))
        a.top--;
    while (only_one && what_is_in(t, a, a.bottom + 1))
        a.bottom++;
    if (a.top < a.bottom && !what_is_in(t, a, a.top - 1)) {
        int first = what_is_in(t, a, a.top), next = what_is_in(t, a, a.top + 1);
        if ((first & ~next & A_BOLD_ONE) ||
            (first == ANYTHING && next & A_NUMBER))
            a.top++;
    }
    if (a.top < a.bottom && !what_is_in(t, a, a.bottom + 1) &&
        what_is_in(t, a, a.bottom) & ~what_is_in(t, a, a.bottom - 1) &
        A_BOLD_ONE)
        a.bottom--;
    return a;
}

static void insert(struct window *w, int in_rows)
{
    const struct table *t = table_of(w);
    struct area a = selected(t);
    int at = in_rows ? a.top : a.left;
    int n = (in_rows ? a.bottom : a.right) - at + 1;
    if (sheet_has_room(t->cells, in_rows, n))
        changed(w, sheet_insert(t->cells, in_rows, at, n));
    else
        ask(CAUTION, in_rows ? "There is no room for more rows: something is "
            "at the end of the sheet." : "There is no room for more columns: "
            "something is at the end of the sheet.", "OK");
}

static void use_menu(struct window *w, int row)
{
    struct table *t = table_of(w);
    struct sheet *s = t->cells;
    struct area a = selected(t), sorted;
    int look = sheet_look(s, t->row, t->column), rows = a.bottom - a.top + 1;
    busy();
    switch (row) {
    case INSERT_ROWS:
    case INSERT_COLUMNS:
        insert(w, row == INSERT_ROWS);
        break;
    case DELETE_ROWS:
        changed(w, sheet_delete(s, 1, a.top, rows));
        break;
    case DELETE_COLUMNS:
        changed(w, sheet_delete(s, 0, a.left, a.right - a.left + 1));
        break;
    case FILL_DOWN:
    case FILL_RIGHT:
        changed(w, sheet_fill(s, &a, row == FILL_DOWN));
        break;
    case SORT_UP:
    case SORT_DOWN:
        sorted = what_to_sort(t);
        if (all_right(w))
            changed(w, sheet_sort(s, &sorted, t->column, row == SORT_DOWN));
        break;
    case BOLD_LETTERS:
        changed(w, sheet_set_look(s, &a, IS_BOLD, ~look & IS_BOLD));
        break;
    default:
        changed(w, sheet_set_look(s, &a, NUMBER_LOOK, row - FIRST_LOOK));
    }
}

static int can_use(const struct table *t, int row)
{
    struct area a = selected(t);
    int look = sheet_look(t->cells, t->row, t->column);
    switch (row) {
    case INSERT_ROWS:
    case DELETE_ROWS:       return !WHOLE_COLUMNS(&a);
    case INSERT_COLUMNS:
    case DELETE_COLUMNS:    return !WHOLE_ROWS(&a);
    case FILL_DOWN:         return a.bottom > 0;
    case FILL_RIGHT:        return a.right > 0;
    case BOLD_LETTERS:      return look & IS_BOLD ? CHECKED : 1;
    }
    return row - FIRST_LOOK == (look & NUMBER_LOOK) ? CHECKED : 1;
}

/* ---- cut, copy and paste ------------------------------------------------ */

static void forget_copied(void)
{
    forget_cut();
    if (copied.cells)
        sheet_free(copied.cells);
    copied.cells = 0;
}

static void copy(struct window *w, int cut)
{
    struct table *t = table_of(w);
    struct area a = selected(t), all = a, used = sheet_used(t->cells);
    int n = 0;
    if (!all_right(w))
        return;
    if (WHOLE_COLUMNS(&a))
        a.bottom = max(used.bottom, 0);
    if (WHOLE_ROWS(&a))
        a.right = max(used.right, 0);
    busy();
    forget_copied();
    char *text = sheet_as_text(t->cells, &a, &n);
    struct sheet *cells = text ? sheet_copy(t->cells, &a) : 0;
    if (!cells) {
        no_memory_for_this();
    } else if (set_clipboard(text, n)) {
        copied = (struct copied){ .cells = cells, .from = a, .cut = all,
                                  .cut_from = cut ? t->cells : 0,
                                  .state = sheet_state(t->cells) };
        copied_number = clipboard_number;
        cut_window = w;
        redraw(w);
    } else {
        sheet_free(cells);
    }
    free(text);
}

static void paste(struct window *w)
{
    struct table *t = table_of(w);
    struct area a = selected(t), to = a;
    struct copied text = { .is_plain = 1 }, *c = &copied;
    if (!copied.cells || copied_number != clipboard_number) {
        text.cells = sheet_from_text(clipboard, clipboard_size, &text.from);
        c = &text;
    }
    if (!c->cells) {
        no_memory_for_this();
        return;
    }
    busy();
    /* It is there several times if what is selected is so large. */
    int height = c->from.bottom - c->from.top + 1;
    int width = c->from.right - c->from.left + 1;
    if (WHOLE_COLUMNS(&a) || WHOLE_ROWS(&a) ||
        (a.bottom - a.top + 1) % height || (a.right - a.left + 1) % width) {
        to.bottom = a.top + height - 1;
        to.right = a.left + width - 1;
    }
    if (to.bottom >= ROWS || to.right >= COLUMNS) {
        ask(CAUTION, "There is no room for this here.", "OK");
    } else {
        struct sheet *from = c->cut_from;
        int leaves = from && from != t->cells && is_cut(table_of(cut_window));
        if (changed(w, sheet_paste(t->cells, c, &to))) {
            select(w, to.top, to.left, to.bottom, to.right);
            if (leaves)
                changed(cut_window, sheet_clear(from, &c->cut));
        }
    }
    if (text.cells)
        sheet_free(text.cells);
}

/* ---- finding ------------------------------------------------------------ */

static int contains(const char *s, const char *word)
{
    while (*s && !begins_with(s, word))
        s++;
    return *s != '\0';
}

static int find(struct window *w, const char *word)
{
    struct table *t = table_of(w);
    char *text = t->text;
    struct area all = { 0, 0, ROWS - 1, COLUMNS - 1 };
    int row = t->row, column = t->column + 1, around = 0;
    if (!take(w))
        return FOUND;
    for (;; column++) {
        const struct cell *c = sheet_next(t->cells, &all, &row, &column);
        if (!c && around++)
            return NOT_FOUND;
        if (!c) {
            row = 0;
            column = -1;
            continue;
        }
        cell_content(c, text);
        if (!contains(text, word) &&
            !contains(cell_shown(c, text, MOST_DIGITS), word)) {
            if (around && row == t->row && column == t->column)
                return NOT_FOUND;
            continue;
        }
        if (row == t->row && column == t->column)
            return FOUND_SAME;
        go_to(w, row, column, 0);
        return FOUND;
    }
}

/* ---- files -------------------------------------------------------------- */

static const char csv[] = ".csv";

static int is_changed(struct window *w)
{
    struct table *t = table_of(w);
    return sheet_changed(t->cells) ||
           (t->doing && strcmp(t->field.text, content_of(t)) != 0);
}

static int is_empty(struct window *w)
{
    return sheet_used(table_of(w)->cells).bottom < 0;
}

static void set_saved(struct window *w, int saved)
{
    struct sheet *s = table_of(w)->cells;
    if (saved)
        sheet_saved(s);
    else
        s->saved = -1;
}

/* Before it is written. */
static int prepare(struct window *w, const char *path)
{
    struct table *t = table_of(w);
    char text[400];
    t->is_csv = compare(ending_of(path), csv) == 0;
    if (!t->is_csv)
        return 1;
    if (!t->cells->separator)
        t->cells->separator = ',';
    int more = sheet_is_more(t->cells), loses = t->cells->loses;
    if ((more || loses) && !t->knows) {
        snprintf(text, sizeof(text), "“%s” would lose %s%s%s: a .csv only has "
                 "what the cells show.", name_of(path),
                 more ? "its formulas and looks" : "",
                 more && loses ? ", and " : "",
                 loses ? "the line ends and tabs in its texts" : "");
        int answer = ask(CAUTION, text, "As .sheet|As .csv|Cancel");
        if (answer != 1)
            return answer ? 0 : -1;
        t->knows = 1;
    }
    return all_right(w);
}

static int write_sheet(struct window *w, int fd)
{
    return sheet_write(table_of(w)->cells, fd, table_of(w)->is_csv);
}

static const struct paper_kind paper_kind = {
    .what = "sheet", .ending = ".sheet", .is_changed = is_changed,
    .is_empty = is_empty, .set_saved = set_saved, .prepare = prepare,
    .write = write_sheet,
};

/* ---- on paper ----------------------------------------------------------- */

#define PAPER_ROWS (PAPER_H / LINE)

/* The columns of a page, and where they end. 0 if there is no such page. */
static int columns_of(const struct table *t, int page, int *first, int *last)
{
    int right = sheet_used(t->cells).right, x;
    for (*first = 0; *first <= right; *first = *last + 1) {
        x = width_of(t, *first) + 1;
        for (*last = *first; *last < right &&
             x + width_of(t, *last + 1) <= PAPER_W; x += width_of(t, *last))
            ++*last;
        if (page-- == 0)
            return 1;
    }
    return 0;
}

/* First all that is below each other, and then what is beside it. */
static int draw_page(struct window *w, int page)
{
    const struct table *t = table_of(w);
    int count = sheet_used(t->cells).bottom + 1, first, last;
    int pages = (count + PAPER_ROWS - 1) / PAPER_ROWS;
    if (!count || !columns_of(t, page / pages, &first, &last))
        return 0;
    int from = page % pages * PAPER_ROWS, rows = min(count - from, PAPER_ROWS);
    int right = 1 + column_x(t, last + 1) - column_x(t, first);
    fill(0, 0, 1, rows * LINE + 1, GREY);
    fill(0, 0, right, 1, GREY);
    draw_grid(t, 1, 1, first, right, rows);
    /* Behind the last column, a long text goes on up to the edge, and else on
     * the next page. */
    if (last == sheet_used(t->cells).right)
        right = PAPER_W;
    struct rect r = { 0, 0, right, PAPER_H }, before = clip_to(&r);
    for (int i = 0; i < rows; i++)
        draw_cells_of(t, from + i, 1 + i * LINE, first, 1, right);
    clip_back(&before);
    return 1;
}

static int print(struct window *w, struct printing *p)
{
    struct table *t = table_of(w);
    const char *name = t->paper.name;
    snprintf(t->plain_name, strlen(name) - strlen(ending_of(name)) + 1, "%s",
             name);
    *p = (struct printing){ .what = "sheet", .name = t->plain_name,
                            .draw = draw_page, .width = PAPER_W,
                            .height = PAPER_H };
    return !is_empty(w) && sheet_is_right(t->cells);
}

/* ---- the window --------------------------------------------------------- */

static int can(struct window *w, int command)
{
    const struct table *t = table_of(w);
    const struct sheet *s = t->cells;
    struct area a = selected(t);
    int row = a.top, column = a.left;
    if (command >= DO_OWN && command < DO_WINDOW)
        return can_use(t, command - DO_OWN);
    switch (command) {
    case DO_NEW:
    case DO_SAVE_AS:    return 1;
    case DO_SAVE:       return paper_can_save(&t->paper);
    case DO_UNDO:       return t->doing || s->undo;
    case DO_REDO:       return !t->doing && s->redo;
    }
    if (t->doing)
        return field_can(&t->field, command);
    switch (command) {
    case DO_CUT:
    case DO_COPY:       return sheet_next(s, &a, &row, &column) != 0;
    case DO_PASTE:      return clipboard_size > 0;
    case DO_SELECT_ALL: return 1;
    }
    return 0;
}

static void undo(struct window *w, int again)
{
    struct table *t = table_of(w);
    struct area a;
    if (t->doing) {
        stop_typing(w);
        return;
    }
    if (again)
        sheet_redo(t->cells, &a);
    else
        sheet_undo(t->cells, &a);
    changed(w, 1);
    select(w, a.top, a.left, a.bottom, a.right);
    show_selected(w, a.top, a.left);
}

static void command(struct window *w, int command)
{
    struct table *t = table_of(w);
    int for_line = command == DO_CUT || command == DO_COPY ||
                   command == DO_PASTE || command == DO_SELECT_ALL;
    if (t->doing && for_line) {
        field_command(&t->field, command);
        t->name_from = t->name_to = 0;
        redraw(w);
        paper_title(&t->paper);
        return;
    }
    if (command != DO_UNDO && command != DO_NEW && !take(w))
        return;
    switch (command) {
    case DO_NEW:
        open_sheets();
        break;
    case DO_SAVE:
        paper_save(&t->paper);
        break;
    case DO_SAVE_AS:
        paper_save_as(&t->paper);
        break;
    case DO_UNDO:
    case DO_REDO:
        undo(w, command == DO_REDO);
        break;
    case DO_CUT:
        copy(w, 1);
        break;
    case DO_COPY:
        copy(w, 0);
        break;
    case DO_PASTE:
        paste(w);
        break;
    case DO_SELECT_ALL:
        select_all(w);
        break;
    default:
        use_menu(w, command - DO_OWN);
    }
}

static void resized(struct window *w)
{
    struct table *t = table_of(w);
    w->h -= w->h % LINE;
    t->field.r = line_place(w);
    arrange(w);
}

static void tick(struct window *w)
{
    struct table *t = table_of(w);
    if (w == active && t->doing)
        redraw_line(w);
    if (copied_number != clipboard_number)
        forget_copied();
    paper_tick(&t->paper);
}

static int may_close(struct window *w)
{
    return take(w) && paper_may_close(w->data);
}

static void close_sheet(struct window *w)
{
    struct table *t = table_of(w);
    if (copied.cut_from == t->cells)
        forget_cut();
    paper_closed(&t->paper);
    sheet_free(t->cells);
    free(t);
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES | BY_LINES | SIDEWAYS,
    .min_w = SIDE + 2 * USUAL, .min_h = 5 * LINE, .line = LINE,
    .header = HEADER, .stop = stop,
    .draw = draw, .draw_header = draw_header, .click = click,
    .click_header = click_header, .key = key, .tick = tick, .run = run,
    .resized = resized, .may_close = may_close, .close = close_sheet,
    .can = can, .command = command, .pointer = pointer,
    .pointer_header = pointer_header, .menu_name = "Cells", .menu = menu,
    .find = find, .print = print,
};

/* ---- what others call --------------------------------------------------- */

static const char *const problems[] = {
    [TOO_LARGE] = "is too large for Sheet. Only its beginning is here, without "
                  "a name: the file stays as it is.",
    [NONSENSE] = "has lines that make no sense. The others are here, without a "
                 "name: the file stays as it is.",
    [NO_MEMORY] = "needs more memory than there is.",
    [NO_SHEET] = "isn't a sheet.",
    [TOO_NEW] = "was made with a newer OctoOS.",
    [FAILED] = "can't be read.",
};

/* A window for a file, or if path is empty for something new. */
static void open_table(const char *path)
{
    struct table *t = malloc(sizeof(*t));
    struct window *w = 0;
    enum loaded loaded = LOADED;
    if (t) {
        memset(t, 0, sizeof(*t));
        t->cells = sheet_new();
    }
    if (!t || !t->cells) {
        free(t);
        no_memory_for_this();
        return;
    }
    t->first = -1;
    if (*path) {
        busy();
        forget();
        t->is_csv = compare(ending_of(path), csv) == 0;
        loaded = sheet_load(t->cells, path, t->is_csv);
    }
    /* A table has no widths: all of it should be seen. */
    for (int i = sheet_used(t->cells).right; i >= 0 && t->is_csv; i--)
        t->cells->widths[i] = (unsigned short)min(fitting_width(t, i), 200);
    int is_part = loaded == TOO_LARGE || loaded == NONSENSE;
    paper_init(&t->paper, &paper_kind, is_part ? "" : path);
    if (loaded == LOADED || is_part)
        w = open_window(&kind, t->paper.name, WIDTH, HEIGHT, t);
    if (w) {
        w->new_item = "New Sheet";
        paper_opened(&t->paper, w);
        sheet_calculate(t->cells, 10 * AT_ONCE);
        arrange(w);
        look_at_selected(w);
    } else {
        sheet_free(t->cells);
        free(t);
    }
    if (loaded != LOADED)
        complain_about(name_of(path), problems[loaded]);
}

void open_sheets(void)
{
    open_table("");
}

void open_sheet(const char *path)
{
    if (!paper_is_open(&paper_kind, path))
        open_table(path);
}
