#include "desktop.h"
#include "document.h"

/* Notes: texts in windows. How a long one is kept in memory and broken into
 * rows is in document.c. */

#define LINE      12            /* one dot more than SMALL_HEIGHT, so that
                                 * nothing touches the edge of the window */
#define WIDTH     384           /* of a new window: a line of 80 characters */
#define MARGIN    8             /* at both sides of the text */
#define TOP       4             /* above it, also when it is scrolled: no row
                                 * is ever cut, neither there nor below */
#define HEIGHT    (TOP + 18 * LINE)
#define PATH_SIZE 766           /* the longest the kernel takes, with a NUL */
#define LONG      65536         /* bytes: this may take a moment */
#define FAR       (1 << 20)     /* dots: no row is that wide */

struct note {
    struct document text;
    char path[PATH_SIZE];       /* empty if the text isn't on the disk */
    char name[256];             /* what the title says */
    struct dir_entry entry;     /* the file, when it was read or written */
    unsigned seen;              /* machine.disk_changes at the last look */
    int goal;                   /* the caret comes from so many dots from the
                                 * left, if it moves up or down; or -1 */
};

static int max(int a, int b) { return a > b ? a : b; }
static int min(int a, int b) { return a < b ? a : b; }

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

static void draw_text_row(struct window *w, struct document *d, int row)
{
    int start = doc_row_start(d, row), next = doc_row_start(d, row + 1);
    int n = doc_row_end(d, row) - start, x = 0, y = row_y(row);
    const char *s = doc_bytes(d, start, n);
    for (int i = 0, end; i < n; i = end + 1) {
        for (end = i; end < n && s[end] != '\t'; end++)
            ;
        x = draw_bytes(SMALL, MARGIN + x, y, s + i, end - i, BLACK) - MARGIN;
        x = doc_advance(x, '\t');
    }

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

/* ---- editing ------------------------------------------------------------ */

static void show_title(struct window *w)
{
    struct note *n = w->data;
    char title[sizeof(w->title)];
    snprintf(title, sizeof(title), "%s%s", doc_changed(&n->text) ? "• " : "",
             n->name);
    if (strcmp(title, w->title) != 0)
        set_title(w, title);
}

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
    show_title(w);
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
        put(w, TYPED, d->crlf ? "\r\n" : "\n", 1 + d->crlf);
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

/* Small and capital letters are the same in names. */
static int is_same(const char *a, const char *b)
{
    uint32_t c, d;
    while (*a && *b) {
        int n = utf8_get(a, 4, &c), m = utf8_get(b, 4, &d);
        if (n == 0 || m == 0) {
            n = m = 1;
            c = (unsigned char)*a;
            d = (unsigned char)*b;
        }
        if (utf8_small(c) != utf8_small(d))
            return 0;
        a += n;
        b += m;
    }
    return *a == *b;
}

/* What follows the last slash. */
static const char *name_in(const char *path)
{
    const char *name = path;
    for (; *path; path++)
        if (*path == '/')
            name = path + 1;
    return name;
}

/* Is this the path of a folder, or of something in it? */
static int is_in(const char *path, const char *folder)
{
    char start[PATH_SIZE];
    size_t length = strlen(folder);
    if (strlen(path) < length || (path[length] && path[length] != '/'))
        return 0;
    snprintf(start, sizeof(start), "%s", path);
    start[length] = '\0';
    return is_same(start, folder);
}

/* Has the text a file to be saved in? One that was thrown away doesn't
 * count: with the trash the new text would be gone as well. */
static int has_file(const struct note *n)
{
    return *n->path && !is_in(n->path, TRASH);
}

/* What the kernel has said may be about something else. */
static void forget_messages(void)
{
    char text[8];
    last_message(text, sizeof(text));
}

/* What a directory says about something in it. 0 if it isn't there. */
static int find(const char *path, struct dir_entry *e)
{
    char folder[PATH_SIZE];
    const char *name = name_in(path);
    unsigned pos = 0;
    int found = 0;
    snprintf(folder, sizeof(folder), "%s", path);
    folder[name - path] = '\0';
    while (!found && list_dir(folder, &pos, e) == 1)
        found = is_same(e->name, name);
    forget_messages();
    return found;
}

/* Where a name leads that was typed, from a folder on. What is there is
 * written as in its directory. 0 if that gets too long. */
static int make_path(char path[PATH_SIZE], const char *folder,
                     const char *typed)
{
    struct dir_entry e;
    int n = 0;
    if (*typed != '/' && folder[1])
        for (; folder[n]; n++)
            path[n] = folder[n];
    while (*typed) {
        int length = 0;
        while (typed[length] && typed[length] != '/')
            length++;
        if (length == 2 && typed[0] == '.' && typed[1] == '.') {
            while (n > 0 && path[--n] != '/')
                ;
        } else if (length > 0 && !(length == 1 && typed[0] == '.')) {
            if (n + 1 + length >= PATH_SIZE)
                return 0;
            path[n] = '/';
            memcpy(path + n + 1, typed, (size_t)length);
            path[n + 1 + length] = '\0';
            if (find(path, &e) && n + 1 + strlen(e.name) < PATH_SIZE)
                memcpy(path + n + 1, e.name, strlen(e.name) + 1);
            n += (int)strlen(path + n);
        }
        typed += length;
        while (*typed == '/')
            typed++;
    }
    if (n == 0)
        path[n++] = '/';
    path[n] = '\0';
    return 1;
}

/* A question or a message with a name in it. */
static int ask_about(const char *before, const char *name, const char *after,
                     const char *buttons)
{
    char text[400];
    snprintf(text, sizeof(text), "%s“%s”%s", before, name, after);
    return ask(CAUTION, text, buttons);
}

static void complain_about(const char *name, const char *what)
{
    char text[400];
    snprintf(text, sizeof(text), "“%s” %s", name, what);
    complain(text);
}

/* Returns 1 if the text is safely on the disk. If not, a file that was there
 * is as it was. */
static int write_file(struct window *w, const char *path)
{
    struct note *n = w->data;
    struct document *d = &n->text;
    busy();
    forget_messages();
    /* In one piece it needs the least memory there. */
    const char *bytes = doc_bytes(d, 0, d->size);
    int fd = open(path, O_WRONLY), written = 0;
    if (fd >= 0) {
        written = write(fd, bytes, d->size);
        if (close(fd) < 0)
            fd = -1;
    }
    if (fd < 0 || written != d->size) {
        complain_about(name_in(path), "couldn't be saved.");
        return 0;
    }
    /* Another window may have the file that was there before. */
    for (struct window *other = windows; other; other = other->below) {
        struct note *o = other->data;
        if (other->kind == w->kind && is_same(o->path, path))
            o->entry.size = 0xFFFFFFFF;
    }
    if (path != n->path)
        snprintf(n->path, sizeof(n->path), "%s", path);
    find(path, &n->entry);
    snprintf(n->name, sizeof(n->name), "%s", name_in(path));
    doc_saved(d);
    show_title(w);
    return 1;
}

/* May a file be written there, under a new name? If not, it has been said
 * why. */
static int is_free(const char *path)
{
    const char *name = name_in(path);
    struct dir_entry e;
    int fd;
    for (const char *c = name; *c; c++) {
        if (strchr("\"*:<>?\\|", *c) || (*c == '.' && !c[1])) {
            ask(CAUTION, "A name can't contain any of \" * : < > ? \\ | and "
                "can't end in a dot.", "OK");
            return 0;
        }
    }
    if (!*name || (find(path, &e) && e.is_dir)) {
        ask_about("There is a folder ", *name ? name : "OctoOS",
                  " already.", "OK");
        return 0;
    }
    fd = open(path, O_TRY);
    if (fd == E_MISSING)
        return 1;
    if (fd < 0) {
        complain_about(name, "can't be saved there.");
        return 0;
    }
    close(fd);
    return ask_about("There is a file ", name, " already. Replace it?",
                     "Replace|Cancel") == 0;
}

/* Ask for a name until it works, or not any more. */
static int save_as(struct window *w)
{
    struct note *n = w->data;
    char folder[PATH_SIZE], path[PATH_SIZE], name[256], text[700];
    snprintf(folder, sizeof(folder), "%s", has_file(n) ? n->path :
             directory_in_front ? directory_in_front() : "/");
    if (has_file(n))
        folder[max((int)(name_in(folder) - folder) - 1, 1)] = '\0';
    snprintf(name, sizeof(name), "%s%s", n->name,
             *n->path || strchr(n->name, '.') ? "" : ".txt");
    const char *where = folder[1] ? name_in(folder) : "OctoOS";
    if (*n->path && !has_file(n))
        snprintf(text, sizeof(text), "“%s” is in the trash. Save this text "
                 "in “%s” as:", n->name, where);
    else
        snprintf(text, sizeof(text), "Save this text in “%s” as:", where);
    for (;;) {
        if (ask_text(NOTE, text, name, sizeof(name), "Save|Cancel") != 0)
            return 0;
        for (int i = (int)strlen(name); i > 0 && name[i - 1] == ' '; )
            name[--i] = '\0';
        if (!make_path(path, folder, name))
            ask(CAUTION, "This name is too long.", "OK");
        else if (*name && is_free(path) && write_file(w, path))
            return 1;
    }
}

/* Has another program changed the file? */
static int is_other_file(const struct dir_entry *a, const struct dir_entry *b)
{
    return a->size != b->size || a->second != b->second ||
           a->minute != b->minute || a->hour != b->hour ||
           a->day != b->day || a->month != b->month || a->year != b->year;
}

/* Returns 1 if the text is safely on the disk. */
static int save(struct window *w)
{
    struct note *n = w->data;
    struct dir_entry now;
    if (!has_file(n))
        return save_as(w);
    if (find(n->path, &now) && is_other_file(&now, &n->entry) &&
        ask_about("", n->name, " has changed on the disk since you opened "
                  "it. Replace it?", "Replace|Cancel") != 0)
        return 0;
    return write_file(w, n->path);
}

static const char no_memory[] = "needs more memory than there is.";

/* Read a file. Returns 0 if that didn't work, and has said why. */
static int load(struct document *d, const char *path, unsigned size)
{
    static const char too_long[] =
        "is too long. A text can have 1 MB at most.";
    const char *name = name_in(path), *why = 0;
    int fd, n = 0, lines = 0;
    forget_messages();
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
            why = too_long;
        else if (!doc_reserve(d, d->size ? 1 : (int)size + 1024))
            why = no_memory;
        else if ((n = read(fd, d->bytes + d->gap, d->room - d->size)) < 0)
            why = "can't be read.";
    } while (!why && n > 0);
    close(fd);
    for (int i = 0; i < d->size && !why; i++) {
        if (!d->bytes[i])
            why = "isn't a text.";
        if (d->bytes[i] == '\n' && lines++ == 0)
            d->crlf = i > 0 && d->bytes[i - 1] == '\r';
    }
    if (why)
        complain_about(name, why);
    return !why;
}

/* ---- the window --------------------------------------------------------- */

static int can(struct window *w, int command)
{
    const struct note *n = w->data;
    const struct document *d = &n->text;
    switch (command) {
    case DO_SAVE:       return !*n->path || doc_changed(d);
    case DO_SAVE_AS:    return 1;
    case DO_UNDO:       return d->undo != 0;
    case DO_REDO:       return d->redo != 0;
    case DO_CUT:
    case DO_COPY:       return d->from != d->to;
    case DO_PASTE:      return clipboard_size > 0;
    case DO_SELECT_ALL: return d->size > 0;
    }
    return 0;
}

static void command(struct window *w, int command)
{
    struct document *d = &((struct note *)w->data)->text;
    switch (command) {
    case DO_SAVE:
        save(w);
        break;
    case DO_SAVE_AS:
        save_as(w);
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

/* If somebody else has deleted the file, the text is only here. */
static void look_for_file(struct window *w)
{
    struct note *n = w->data;
    struct dir_entry e;
    if (*n->path && !find(n->path, &e)) {
        n->text.saved = -1;
        show_title(w);
    }
}

static void tick(struct window *w)
{
    struct note *n = w->data;
    if (w == active)
        redraw_caret(w);
    if (n->seen != machine.disk_changes)
        look_for_file(w);
    n->seen = machine.disk_changes;
}

static int close_note(struct window *w)
{
    struct note *n = w->data;
    look_for_file(w);
    if (doc_changed(&n->text) && (*n->path || n->text.size > 0)) {
        int answer = ask_about("Save changes to ", n->name, "?",
                               "Save|Don't Save|Cancel");
        if (answer == 2 || (answer == 0 && !save(w)))
            return 0;
    }
    doc_free(&n->text);
    free(n);
    return 1;
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES | BY_LINES,
    .min_w = 120, .min_h = TOP + 7 * LINE, .line = LINE,
    .draw = draw, .click = click, .key = key, .tick = tick,
    .resized = resized, .close = close_note, .can = can, .command = command,
    .pointer = pointer,
};

/* ---- what others call --------------------------------------------------- */

/* A window for a file, or for a new text if path is empty. */
static void open_note(const char *path, const char *name)
{
    struct note *n = malloc(sizeof(*n));
    if (!n) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(n, 0, sizeof(*n));
    snprintf(n->path, sizeof(n->path), "%s", path);
    snprintf(n->name, sizeof(n->name), "%s", name);
    n->goal = -1;
    struct window *w = 0;
    int ready = 1;
    if (*path) {
        busy();
        find(path, &n->entry);
        ready = load(&n->text, path, n->entry.size);
    }
    if (ready && !doc_wrap(&n->text, WIDTH - 2 * MARGIN)) {
        complain_about(name, no_memory);
        ready = 0;
    }
    if (ready)
        w = open_window(&kind, name, WIDTH, HEIGHT, n);
    if (!w) {
        doc_free(&n->text);
        free(n);
        return;
    }
    set_total(w, row_y(n->text.count));
    caret_now();
}

/* The window whose title has that name, or whose file has that path. */
static struct window *window_of(const char *name, const char *path)
{
    for (struct window *w = windows; w; w = w->below) {
        const struct note *n = w->data;
        if (w->kind == &kind && is_same(name ? n->name : n->path,
                                        name ? name : path))
            return w;
    }
    return 0;
}

/* A new, empty text. */
void open_notes(void)
{
    char name[32] = "Untitled";
    for (int i = 2; window_of(name, 0); i++)
        snprintf(name, sizeof(name), "Untitled %d", i);
    open_note("", name);
}

void open_document(const char *path)
{
    struct window *w = window_of(0, path);
    struct dir_entry now;
    if (w) {
        const struct note *n = w->data;
        /* Somebody else has written to it, and nobody here: read it again. */
        if (!doc_changed(&n->text) && find(path, &now) &&
            is_other_file(&now, &n->entry) && close_window(w))
            w = 0;
    }
    if (w)
        activate(w);
    else if (strlen(path) >= PATH_SIZE)
        ask(CAUTION, "The path of this file is too long.", "OK");
    else
        open_note(path, name_in(path));
}

void path_changed(const char *from, const char *to)
{
    char path[PATH_SIZE];
    for (struct window *w = windows; w; w = w->below) {
        struct note *n = w->data;
        /* Is it the file itself, or a folder that it is in? */
        if (w->kind != &kind || !is_in(n->path, from))
            continue;
        const char *rest = n->path + strlen(from);
        if (to && strlen(to) + strlen(rest) < PATH_SIZE) {
            snprintf(path, sizeof(path), "%s%s", to, rest);
            snprintf(n->path, sizeof(n->path), "%s", path);
            snprintf(n->name, sizeof(n->name), "%s", name_in(path));
        } else {                /* now it is only here */
            *n->path = '\0';
            n->text.saved = -1;
        }
        show_title(w);
    }
}
