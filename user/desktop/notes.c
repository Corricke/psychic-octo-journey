#include "document.h"
#include "paper.h"
#include "print.h"
#include "program.h"

/* Notes: texts in windows, and programs in BASIC, which are texts as well. How
 * a long one is kept in memory and broken into rows is in document.c, and all
 * about its file in paper.c. */

#define LINE      12            /* one dot more than SMALL_HEIGHT, so that
                                 * nothing touches the edge of the window */
#define WIDTH     384           /* of a new window: a line of 80 characters, */
#define WIDE      400           /* or 64 of the font for programs */
#define MARGIN    8             /* at both sides of the text */
#define TOP       4             /* above it, also when it is scrolled: no row
                                 * is ever cut, neither there nor below */
#define HEIGHT    (TOP + 18 * LINE)
#define LONG      65536         /* bytes: this may take a moment */
#define FAR       (1 << 20)     /* dots: no row is that wide */

struct note {
    struct paper paper;
    struct document text;
    int goal;                   /* the caret comes from so many dots from the
                                 * left, if it moves up or down; or -1 */
    int printed;                /* the pages so far end here */
};

/* ---- programs ----------------------------------------------------------- */

static const char basic[] = ".bas";

/* By its name, or as long as it has none, by how it was begun. */
static int is_program(const struct note *n)
{
    const struct paper *p = &n->paper;
    const char *ending = ending_of(p->name);
    return compare(*ending || *p->path ? ending : p->ending, basic) == 0;
}

/* Or a page, for Web? */
static int is_page(const struct note *n)
{
    return kind_by_name(n->paper.name) == WEB_FILE;
}

/* All letters of a program are of one width. */
static int font_for(const struct note *n)
{
    return is_program(n) ? TERMINAL : SMALL;
}

/* ---- drawing ------------------------------------------------------------ */

static int row_y(int row)
{
    return TOP + row * LINE;
}

/* How many rows the window shows. */
static int rows_in(const struct window *w)
{
    return (w->h - TOP) / LINE;
}

/* Blanks at the end of a row may go on outside of it, but not the caret. */
static int place_x(struct document *d, int row, int pos)
{
    return MARGIN + min(doc_x(d, row, pos), d->width + 1);
}

/* The bytes of a row. */
static void draw_bytes_of(struct document *d, int start, int n, int left,
                          int y)
{
    const char *s = doc_bytes(d, start, n);
    int x = 0, blank = char_width(d->font, ' ');
    y += d->font == TERMINAL;
    for (int i = 0, end; i < n; i = end + 1) {
        for (end = i; end < n && s[end] != '\t'; end++)
            ;
        x = draw_bytes(d->font, left + x, y, s + i, end - i, BLACK) - left;
        int from = x;
        x = doc_advance(d, x, '\t');
        /* Who copies the text from the paper gets spaces: at least one, also if
         * there is less room than that. */
        int spaces = on_paper && end < n ? max((x - from) / blank, 1) : 0;
        for (; spaces > 0; spaces--, from += blank)
            draw_text(d->font, left + from, y, " ", BLACK);
    }
}

static void draw_text_row(struct window *w, struct document *d, int row)
{
    int start = doc_row_start(d, row), next = doc_row_start(d, row + 1);
    int y = row_y(row);
    draw_bytes_of(d, start, doc_row_end(d, row) - start, MARGIN, y);

    /* A line end that is selected goes on to the edge of the window. */
    int from = min(d->from, d->to), to = max(d->from, d->to);
    if (from != to && from < next && to > start) {
        int left = from <= start ? 0 : place_x(d, row, from) - 1;
        int right = to >= next && row + 1 < d->count ? w->w
                                                     : place_x(d, row, to);
        fill(left, y, right - left, LINE, INVERTED);
    }
}

/* The caret goes to the free dot at the right of a character. */
static struct rect caret_place(struct document *d)
{
    int row = doc_caret_row(d);
    return (struct rect){ place_x(d, row, d->to) - 1, row_y(row), 1, LINE };
}

static void draw(struct window *w)
{
    struct document *d = &((struct note *)w->data)->text;
    int first = w->scroll / LINE, end = min(first + rows_in(w), d->count);
    for (int row = first; row < end; row++)
        if (is_seen(0, row_y(row), w->w, LINE))
            draw_text_row(w, d, row);
    int row = doc_caret_row(d);
    /* The foot of the row above the first one would be seen, too. */
    if (caret && w == active && d->from == d->to &&
        row >= first && row < end) {
        struct rect r = caret_place(d);
        fill(r.x, r.y, r.w, r.h, BLACK);
    }
}

/* ---- on paper ----------------------------------------------------------- */

static int draw_page(struct window *w, int page)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    int at = page ? n->printed : 0;
    if (page && at == d->size)
        return 0;
    for (int y = 0; at >= 0 && y + LINE <= PAPER_H; y += LINE) {
        int start = at, end = doc_row_on_paper(d, start, PAPER_W, &at);
        draw_bytes_of(d, start, end - start, 0, y);
    }
    n->printed = at < 0 ? d->size : at;
    return 1;
}

static int printed(struct window *w)
{
    const struct note *n = w->data;
    return n->printed / (n->text.size / 1000 + 1);
}

static int print(struct window *w, struct printing *p)
{
    const struct note *n = w->data;
    paper_prints(&n->paper, is_program(n) ? "program" : "note", p);
    p->draw = draw_page;
    p->done = printed;
    return n->text.size > 0;
}

/* ---- drawing again ------------------------------------------------------ */

static void redraw_rows(struct window *w, int first, int last)
{
    redraw_part(w, 0, row_y(first), w->w, (last - first + 1) * LINE);
}

static void redraw_caret(struct window *w)
{
    struct document *d = &((struct note *)w->data)->text;
    struct rect r = caret_place(d);
    if (d->from == d->to)
        redraw_part(w, r.x, r.y, r.w, r.h);
}

/* ---- moving the caret and selecting ------------------------------------- */

static void show_caret(struct window *w)
{
    struct rect r = caret_place(&((struct note *)w->data)->text);
    scroll_into_view(w, r.y - TOP, TOP + LINE);
}

/* Draw the rows between two places. */
static void redraw_between(struct window *w, int a, int b)
{
    struct document *d = &((struct note *)w->data)->text;
    if (a != b)
        redraw_rows(w, doc_row_of(d, min(a, b)), doc_row_of(d, max(a, b)));
}

static void select(struct window *w, int from, int to, int at_end)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    int one = d->from == d->to && from == to;
    redraw_caret(w);
    if (!one) {                 /* only what changes between black and white */
        redraw_between(w, d->from, from);
        redraw_between(w, d->to, to);
    }
    d->from = from;
    d->to = to;
    d->at_end = at_end;
    d->run = ONCE;
    n->goal = -1;
    if (w == active)
        caret_now();
    redraw_caret(w);
}

/* The caret goes there, and with Shift all on the way is selected. */
static void move_to(struct window *w, int to, int at_end, int mods)
{
    struct document *d = &((struct note *)w->data)->text;
    select(w, mods & MOD_SHIFT ? d->from : to, to, at_end);
    show_caret(w);
}

/* Up or down by so many rows, as straight as it can be. */
static void move_rows(struct window *w, int n, int mods)
{
    struct note *note = w->data;
    struct document *d = &note->text;
    int row = doc_caret_row(d), at_end;
    int goal = note->goal < 0 ? doc_x(d, row, d->to) : note->goal;
    int to = doc_place(d, row + n, goal, &at_end);
    move_to(w, to, at_end, mods);
    note->goal = goal;
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct document *d = &((struct note *)w->data)->text;
    /* A window may go on below the screen, but the mouse doesn't. */
    int start = y - w->scroll, lowest = SCREEN_H - 1 - w->y;
    int at_end, held = clicks != 2;
    for (;;) {
        int outside = y < w->scroll || y >= w->scroll + w->h;
        int row = y < TOP ? -1 : (y - TOP) / LINE;
        if (!outside)
            row = max(row, w->scroll / LINE);
        int to = doc_place(d, row, x - MARGIN, &at_end);
        int from = mods & MOD_SHIFT ? d->from : to;
        if (clicks == 2) {
            for (from = to; doc_word_before(d, from); )
                from = doc_previous(d, from);
            for (; doc_word_after(d, to); at_end = 0)
                to = doc_next(d, to);
        }
        select(w, from, to, at_end);
        if (outside)
            show_caret(w);
        if (!held)
            break;
        if (!outside && y - w->scroll == lowest && start != lowest)
            scroll_to(w, w->scroll + LINE);
        mods |= MOD_SHIFT;              /* what follows selects */
        held = mouse_held(w, &x, &y);   /* where it was let go counts, too */
    }
}

/* ---- finding a word ----------------------------------------------------- */

/* Where what is selected is on the screen. */
static struct rect selected_place(struct window *w)
{
    struct document *d = &((struct note *)w->data)->text;
    int first = doc_row_of(d, min(d->from, d->to));
    int last = doc_row_of(d, max(d->from, d->to));
    return (struct rect){ w->x, w->y + row_y(first) - w->scroll, w->w,
                          (last - first + 1) * LINE };
}

static int find(struct window *w, const char *word)
{
    struct document *d = &((struct note *)w->data)->text;
    int first = min(d->from, d->to), last = max(d->from, d->to);
    int from = last, to;
    if (d->size > LONG)
        busy();
    if (!doc_find(d, word, &from, &to)) {
        from = 0;
        if (!doc_find(d, word, &from, &to))
            return NOT_FOUND;
    }
    select(w, from, to, 0);
    struct rect r = selected_place(w);
    if (r.y < w->y + TOP || r.y + r.h > w->y + w->h)    /* to the middle */
        scroll_to(w, (doc_row_of(d, from) - rows_in(w) / 2) * LINE);
    if (from != first || to != last)
        return FOUND;
    keep_in_sight = selected_place(w);
    return FOUND_SAME;
}

/* ---- editing ------------------------------------------------------------ */

/* Something was done to the text that had so many rows before. */
static void show_edit(struct window *w, int count)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    if (d->count != count) {
        set_total(w, row_y(d->count));
        redraw(w);
    } else {
        redraw_rows(w, d->first, d->last);
    }
    n->goal = -1;
    caret_now();
    show_caret(w);
    redraw_caret(w);
    paper_title(&n->paper);
}

/* Put this in the place of what is between two places. */
static void replace(struct window *w, int kind, int from, int to,
                    const char *text, int n)
{
    struct document *d = &((struct note *)w->data)->text;
    int count = d->count;
    if (n > DOC_MOST - d->size + (to - from)) {
        ask(CAUTION, "This text would get too long. It can have 1 MB at "
            "most.", "OK");
        return;
    }
    if (n > LONG)
        busy();
    redraw_caret(w);
    redraw_between(w, d->from, d->to);
    int done = doc_replace(d, kind, from, to, text, n);
    if (!done && n < to - from) {
        if (ask(CAUTION, "There isn't enough memory to undo this later. "
                "Go on?", "Go On|Cancel") != 0)
            return;
        done = doc_replace(d, FOR_GOOD, from, to, text, n);
    }
    if (done)
        show_edit(w, count);
    else
        ask(CAUTION, "There isn't enough memory for this.", "OK");
}

/* The same with what is selected. */
static void put(struct window *w, int kind, const char *text, int n)
{
    const struct document *d = &((struct note *)w->data)->text;
    replace(w, kind, min(d->from, d->to), max(d->from, d->to), text, n);
}

static void undo(struct window *w, int again)
{
    struct document *d = &((struct note *)w->data)->text;
    int count = d->count;
    redraw_caret(w);
    redraw_between(w, d->from, d->to);
    if (again ? doc_redo(d) : doc_undo(d))
        show_edit(w, count);
    else
        ask(CAUTION, "There isn't enough memory for this.", "OK");
}

/* In a program, the new line begins with the same spaces as this one. */
static void break_line(struct window *w)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    int start = min(d->from, d->to), end = start, blanks = 0;
    char text[2 + 80];
    int length = d->crlf ? 2 : 1;
    memcpy(text, d->crlf ? "\r\n" : "\n", 2);
    if (is_program(n)) {
        while (start > 0 && *doc_bytes(d, start - 1, 1) != '\n')
            start--;
        const char *s = doc_bytes(d, start, end - start);
        while (blanks < min(end - start, 80) &&
               (s[blanks] == ' ' || s[blanks] == '\t'))
            text[length++] = s[blanks++];
    }
    put(w, TYPED, text, length);
}

static void key(struct window *w, int key, const struct event *e)
{
    struct document *d = &((struct note *)w->data)->text;
    int first = min(d->from, d->to), last = max(d->from, d->to), to = d->to;
    int left = key == KEY_LEFT || key == '\b', at_end = 0;
    int page = rows_in(w) - 1;

    switch (key) {
    case KEY_LEFT:
    case KEY_RIGHT:
        if (first != last && !(e->mods & MOD_SHIFT))
            to = left ? first : last;
        else
            to = left ? doc_previous(d, to) : doc_next(d, to);
        move_to(w, to, 0, e->mods);
        break;
    case KEY_UP:
    case KEY_DOWN:
        move_rows(w, key == KEY_UP ? -1 : 1, e->mods);
        break;
    case KEY_PAGE_UP:
    case KEY_PAGE_DOWN:
        page = key == KEY_PAGE_UP ? -page : page;
        scroll_to(w, w->scroll + page * LINE);
        move_rows(w, page, e->mods);
        break;
    case KEY_HOME:              /* of the row, or with Ctrl of all */
        to = e->mods & MOD_CTRL ? 0 : doc_row_start(d, doc_caret_row(d));
        move_to(w, to, 0, e->mods);
        break;
    case KEY_END:
        to = doc_place(d, e->mods & MOD_CTRL ? d->count : doc_caret_row(d),
                       FAR, &at_end);
        move_to(w, to, at_end, e->mods);
        break;
    case '\b':
    case KEY_DELETE:
        if (first != last)
            replace(w, ONCE, first, last, "", 0);
        else if (left)
            replace(w, BACKSPACED, doc_previous(d, to), to, "", 0);
        else
            replace(w, DELETED, to, doc_next(d, to), "", 0);
        break;
    case '\n':
        break_line(w);
        break;
    default:
        if ((key >= ' ' || key == '\t') && key < KEY_UP)
            put(w, TYPED, e->key, (int)strlen(e->key));
    }
}

/* ---- cut, copy and paste ------------------------------------------------ */

/* On the clipboard, all lines end in LF. */
static int copy(struct document *d)
{
    int from = min(d->from, d->to), n = max(d->from, d->to) - from, kept = 0;
    if (!set_clipboard(doc_bytes(d, from, n), n))
        return 0;
    for (int i = 0; i < n; i++)
        if (clipboard[i] != '\r' || clipboard[i + 1] != '\n')
            clipboard[kept++] = clipboard[i];
    clipboard[kept] = '\0';
    clipboard_size = kept;
    return 1;
}

static void paste(struct window *w)
{
    const struct document *d = &((struct note *)w->data)->text;
    int lines = 0, n = 0;
    for (int i = 0; i < clipboard_size && d->crlf; i++)
        lines += clipboard[i] == '\n';
    if (lines == 0) {
        put(w, ONCE, clipboard, clipboard_size);
        return;
    }
    char *text = malloc((size_t)(clipboard_size + lines));
    if (!text) {
        ask(CAUTION, "There isn't enough memory for this.", "OK");
        return;
    }
    for (int i = 0; i < clipboard_size; i++) {
        if (clipboard[i] == '\n')
            text[n++] = '\r';
        text[n++] = clipboard[i];
    }
    put(w, ONCE, text, n);
    free(text);
}

/* ---- files -------------------------------------------------------------- */

static int is_changed(struct window *w)
{
    return doc_changed(&((struct note *)w->data)->text);
}

static int is_empty(struct window *w)
{
    return ((struct note *)w->data)->text.size == 0;
}

static void set_saved(struct window *w, int saved)
{
    struct document *d = &((struct note *)w->data)->text;
    if (saved)
        doc_saved(d);
    else
        d->saved = -1;
}

static int write_text(struct window *w, int fd)
{
    struct document *d = &((struct note *)w->data)->text;
    /* In one piece it needs the least memory there. */
    return write(fd, doc_bytes(d, 0, d->size), d->size) == d->size;
}

/* The name may say now that it is a program, or that it isn't one any more. */
static void renamed(struct window *w)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    int font = d->font;
    n->paper.what = is_program(n) ? "program" : "text";
    w->new_item = is_program(n) ? "New Program" : "New Note";
    w->run_item = is_page(n) ? "Show" : 0;
    d->font = font_for(n);
    program_has_note(w);
    if (d->font == font)
        return;
    if (!doc_wrap(d, d->width)) {       /* not enough memory: as before */
        d->font = font;
        doc_wrap(d, d->width);
    }
    d->at_end = 0;
    set_total(w, row_y(d->count));
    show_caret(w);
    redraw(w);
}

static const struct paper_kind paper_kind = {
    .what = "text", .ending = ".txt", .is_changed = is_changed,
    .is_empty = is_empty, .set_saved = set_saved, .write = write_text,
    .renamed = renamed,
};

static const char needs_memory[] = "needs more memory than there is.";

/* Read a file. Returns 0 if that didn't work, and has said why. */
static int load(struct document *d, const char *path, unsigned size)
{
    static const char too_long[] =
        "is too long. A text can have 1 MB at most.";
    const char *name = name_of(path), *problem = 0;
    int fd, n = 0, lines = 0;
    forget();
    if (size > DOC_MOST) {
        complain_about(name, too_long);
        return 0;
    }
    if ((fd = open(path, O_RDONLY)) < 0) {
        complain_about(name, "can't be opened.");
        return 0;
    }
    do {
        d->gap = d->size += n;
        if (d->size > DOC_MOST)
            problem = too_long;
        else if (!doc_reserve(d, d->size ? 1 : (int)size + 1024))
            problem = needs_memory;
        else if ((n = read(fd, d->bytes + d->gap, d->room - d->size)) < 0)
            problem = "can't be read.";
    } while (!problem && n > 0);
    close(fd);
    for (int i = 0; i < d->size && !problem; i++) {
        if (!d->bytes[i])
            problem = "isn't a text.";
        if (d->bytes[i] == '\n' && lines++ == 0)
            d->crlf = i > 0 && d->bytes[i - 1] == '\r';
    }
    if (problem)
        complain_about(name, problem);
    return !problem;
}

/* ---- the window --------------------------------------------------------- */

static int can(struct window *w, int command)
{
    const struct note *n = w->data;
    const struct document *d = &n->text;
    switch (command) {
    case DO_NEW:        return 1;
    case DO_SAVE:       return paper_can_save(&n->paper);
    case DO_SAVE_AS:    return 1;
    case DO_RUN:        return (is_program(n) || is_page(n)) && d->size > 0;
    case DO_UNDO:       return d->undo != 0;
    case DO_REDO:       return d->redo != 0;
    case DO_CUT:
    case DO_COPY:       return d->from != d->to;
    case DO_PASTE:      return clipboard_size > 0;
    case DO_SELECT_ALL: return d->size > 0;
    }
    return 0;
}

/* Web only knows what is on the disk. */
static void show_page(struct window *w)
{
    struct paper *p = &((struct note *)w->data)->paper;
    char text[400];
    snprintf(text, sizeof(text), "Save changes to “%s” first?", p->name);
    if (!is_changed(w) ||
        (ask(NOTE, text, "Save|Cancel") == 0 && paper_save(p)))
        open_page(p->path);
}

static void command(struct window *w, int command)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    switch (command) {
    case DO_NEW:
        if (is_program(n))
            open_basic();
        else
            open_notes();
        break;
    case DO_SAVE:
        paper_save(&n->paper);
        break;
    case DO_SAVE_AS:
        paper_save_as(&n->paper);
        break;
    case DO_RUN:
        if (is_program(n))
            run_program(w);
        else
            show_page(w);
        break;
    case DO_UNDO:
    case DO_REDO:
        undo(w, command == DO_REDO);
        break;
    case DO_CUT:
        if (copy(d))
            put(w, ONCE, "", 0);
        break;
    case DO_COPY:
        copy(d);
        break;
    case DO_PASTE:
        paste(w);
        break;
    case DO_SELECT_ALL:
        select(w, 0, d->size, 0);
        break;
    }
}

/* The same text stays at the top. */
static void resized(struct window *w)
{
    struct document *d = &((struct note *)w->data)->text;
    int width = d->width, pos = doc_row_start(d, w->scroll / LINE);
    w->h = row_y(rows_in(w));
    if (w->w - 2 * MARGIN == width)
        return;
    if (d->size > LONG)
        busy();
    if (!doc_wrap(d, w->w - 2 * MARGIN)) {      /* it stays as it was */
        doc_wrap(d, width);
        w->w = width + 2 * MARGIN;
    }
    d->at_end = 0;
    set_total(w, row_y(d->count));
    scroll_to(w, doc_row_of(d, pos) * LINE);
}

static int pointer(struct window *w, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    return BEAM;
}

static void tick(struct window *w)
{
    if (w == active)
        redraw_caret(w);
    paper_tick(w->data);
}

static int may_close(struct window *w)
{
    return paper_may_close(w->data);
}

static void close_note(struct window *w)
{
    struct note *n = w->data;
    program_loses_note(w);
    paper_closed(&n->paper);
    doc_free(&n->text);
    free(n);
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES | BY_LINES,
    .min_w = 120, .min_h = TOP + 7 * LINE, .line = LINE,
    .draw = draw, .click = click, .key = key, .tick = tick,
    .resized = resized, .may_close = may_close, .close = close_note,
    .can = can, .command = command, .pointer = pointer, .find = find,
    .print = print,
};

/* ---- what others call --------------------------------------------------- */

/* A window for a file, or if path is empty for something new: a text or, with
 * its ending, a program. */
static void open_note(const char *path, const char *ending)
{
    struct note *n = malloc(sizeof(*n));
    if (!n) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(n, 0, sizeof(*n));
    if (*path)
        busy();
    paper_init(&n->paper, &paper_kind, path,
               ending == basic ? "New Program" : "New Note");
    n->paper.ending = ending;
    n->goal = -1;
    n->text.font = font_for(n);
    struct window *w = 0;
    int width = is_program(n) ? WIDE : WIDTH;
    int ready = !*path || load(&n->text, path, n->paper.entry.size);
    if (ready && !doc_wrap(&n->text, width - 2 * MARGIN)) {
        complain_about(n->paper.name, needs_memory);
        ready = 0;
    }
    if (ready)
        w = open_window(&kind, n->paper.name, width, HEIGHT, n);
    if (!w) {
        doc_free(&n->text);
        free(n);
        return;
    }
    paper_opened(&n->paper, w);
    renamed(w);
    set_total(w, row_y(n->text.count));
    caret_now();
}

void open_notes(void)
{
    open_note("", paper_kind.ending);
}

void open_basic(void)
{
    open_note("", basic);
}

void open_document(const char *path)
{
    if (!paper_is_open(&paper_kind, path))
        open_note(path, paper_kind.ending);
}

void run_document(const char *path)
{
    open_document(path);
    /* If it can't be opened, that has been said. */
    if (active->kind == &kind && possible(DO_RUN))
        run_program(active);
}

const char *note_text(struct window *w, int *size)
{
    struct document *d = &((struct note *)w->data)->text;
    *size = d->size;
    return doc_bytes(d, 0, d->size);
}

struct rect note_select_line(struct window *w, int line)
{
    int size, from = 0;
    const char *s = note_text(w, &size);
    for (; line > 1 && from < size; from++)
        line -= s[from] == '\n';
    int to = from;
    while (to < size && s[to] != '\n' && s[to] != '\r')
        to++;
    select(w, from, to, 0);
    show_caret(w);
    return selected_place(w);
}
