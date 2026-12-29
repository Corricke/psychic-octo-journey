#include "desktop.h"

/*
 * Terminal: the text screen in a window. The shell and the programs know
 * nothing of that. They go on without the window as well, and the serial port
 * types and reads there, too.
 */

#define MARGIN 4
#define CELLS  (CONSOLE_ROWS * CONSOLE_COLS)

/* The cells are counted from the first one of the top row on. */
static struct console_view view;        /* what the window shows */
static int from, to;            /* what is selected lies between these places */
static int selecting;           /* the mouse is held */

/* ---- showing it --------------------------------------------------------- */

static unsigned cell(int i)
{
    return view.cells[i / CONSOLE_COLS][i % CONSOLE_COLS];
}

static int is_space(int i)
{
    return (cell(i) & 0xFF) == ' ';
}

static int first(void)
{
    return from < to ? from : to;
}

static int last(void)
{
    return from < to ? to : from;
}

/* Black on white is what was light on black. Whatever has a ground of another
 * colour is white on black here, and bright letters are bold. Dark grey ones
 * only count as bright for the VGA. */
static int style(int i)
{
    unsigned letter = cell(i) >> 8 & 15, ground = cell(i) >> 12;
    int inverse = ground != 0;
    if (i >= first() && i < last())
        inverse = !inverse;
    return (inverse ? CELL_INVERSE : 0) | (letter > 8 ? CELL_BOLD : 0);
}

static struct rect place(int i)
{
    return (struct rect){ MARGIN + i % CONSOLE_COLS * TERMINAL_WIDTH,
                          MARGIN + i / CONSOLE_COLS * TERMINAL_HEIGHT,
                          TERMINAL_WIDTH, TERMINAL_HEIGHT };
}

static int cursor(void)
{
    return view.row * CONSOLE_COLS + view.col;
}

/* It blinks in the active window, and is an outline in any other. */
static void draw_cursor(const struct window *w)
{
    struct rect r = place(cursor());
    if (!view.cursor_shown || (w == active && !caret))
        return;
    fill(r.x, r.y, r.w, r.h, INVERTED);
    if (w != active)
        fill(r.x + 1, r.y + 1, r.w - 2, r.h - 2, INVERTED);
}

static void draw(struct window *w)
{
    for (int i = 0, n; i < CELLS; i += n) {
        unsigned char text[CONSOLE_COLS];
        struct rect r = place(i);
        int now = style(i);
        for (n = 0; n == 0 || ((i + n) % CONSOLE_COLS && style(i + n) == now);
             n++)
            text[n] = (unsigned char)cell(i + n);
        draw_cells(r.x, r.y, text, n, now);
    }
    draw_cursor(w);
}

static void redraw_cells(struct window *w, int start, int end)
{
    struct rect r = place(start);
    int rows = (end - 1) / CONSOLE_COLS - start / CONSOLE_COLS + 1;
    if (start >= end)
        return;
    if (rows == 1)
        redraw_part(w, r.x, r.y, (end - start) * r.w, r.h);
    else
        redraw_part(w, 0, r.y, w->w, rows * r.h);
}

static void redraw_cursor(struct window *w)
{
    redraw_cells(w, cursor(), cursor() + 1);
}

static void select(struct window *w, int start, int end)
{
    if (start == from && end == to)
        return;
    redraw_cells(w, first(), last());
    from = start;
    to = end;
    redraw_cells(w, first(), last());
}

/* See what is on the console now, and draw again what isn't the same. */
static void look(struct window *w)
{
    static struct console_view now;
    if (console_look(&now) < 0)
        return;
    redraw_cursor(w);
    for (int row = 0; row < CONSOLE_ROWS; row++) {
        int start = CONSOLE_COLS, end = 0, at = row * CONSOLE_COLS;
        for (int i = 0; i < CONSOLE_COLS; i++)
            if (now.cells[row][i] != view.cells[row][i]) {
                start = start < i ? start : i;
                end = i + 1;
            }
        if (start >= end)
            continue;
        redraw_cells(w, at + start, at + end);
        /* What is there now isn't what somebody has selected. */
        if (at + start < last() && at + end > first() && !selecting)
            select(w, 0, 0);
    }
    view = now;
    redraw_cursor(w);
}

/* ---- typing ------------------------------------------------------------- */

/* All that is typed goes through here, since the console may have no room for
 * it now, such as for the rest of a long paste. */
static char *waiting;
static int waiting_len, typed;  /* so much of it has been typed */
static int mark;                /* where the one after a paste is, or 0 */

#define PASTE_BEGIN "\x1b[200~"
#define PASTE_END   "\x1b[201~"
#define MARK        6           /* how long they are */

/* When the console has changed, or at the next tick, there may be room for
 * more. */
static void go_on_typing(void)
{
    if (!waiting)
        return;
    typed += console_type(waiting + typed, waiting_len - typed);
    if (typed == waiting_len) {
        free(waiting);
        waiting = 0;
        waiting_len = typed = mark = 0;
    }
}

/* Forget the rest, but not the mark after a paste that has begun. */
static void stop_typing(void)
{
    if (typed < mark)
        typed = mark;
    waiting_len = mark && typed < mark + MARK ? mark + MARK : typed;
    go_on_typing();
}

/* Where n bytes more can wait, or null. */
static char *room_for(int n)
{
    char *more = realloc(waiting, (size_t)(waiting_len + n));
    if (!more)
        return 0;
    waiting = more;
    return waiting + waiting_len;
}

static void type(const char *text)
{
    int n = (int)strlen(text);
    char *room = room_for(n);
    if (!room)
        return;
    memcpy(room, text, (size_t)n);
    waiting_len += n;
    go_on_typing();
}

/* Some programs, and the shell, ask for marks around it, so that they can
 * tell it from keys. Control characters aren't text, and could end it. */
static void paste(void)
{
    char *room = room_for(clipboard_size + 2 * MARK), *s = room;
    if (!room) {
        complain("There isn't enough memory for that.");
        return;
    }
    if (view.marks) {
        memcpy(s, PASTE_BEGIN, MARK);
        s += MARK;
    }
    for (int i = 0; i < clipboard_size; i++) {
        unsigned char c = (unsigned char)clipboard[i];
        if (c == '\n' || c == '\t' || (c >= ' ' && c != 0x7F))
            *s++ = (char)c;
    }
    if (view.marks) {
        mark = waiting_len + (int)(s - room);
        memcpy(s, PASTE_END, MARK);
        s += MARK;
    }
    waiting_len += (int)(s - room);
    go_on_typing();
}

/* Every key is for the console. Ctrl-C and Ctrl-\ don't wait for what is
 * before them: they are there to end it, and there is always room for them. */
static void key(struct window *w, int key, const struct event *e)
{
    if (key == ('C' & 31) || key == ('\\' & 31)) {
        console_type(e->key, 1);
        stop_typing();
    } else {
        type(e->key);
    }
    caret_now();
    redraw_cursor(w);
}

/* ---- the mouse and the menus -------------------------------------------- */

static int limit(int v, int most)
{
    return v < 0 ? 0 : v > most ? most : v;
}

static int row_at(int y)
{
    return limit((y - MARGIN) / TERMINAL_HEIGHT, CONSOLE_ROWS - 1);
}

/* The place between two cells that is closest. */
static int place_at(int x, int y)
{
    int col = (x - MARGIN + TERMINAL_WIDTH / 2) / TERMINAL_WIDTH;
    return row_at(y) * CONSOLE_COLS + limit(col, CONSOLE_COLS);
}

/* All between two spaces, such as a path. */
static void select_word(struct window *w, int x, int y)
{
    int col = limit((x - MARGIN) / TERMINAL_WIDTH, CONSOLE_COLS - 1);
    int start = row_at(y) * CONSOLE_COLS + col, end = start;
    while (end - start + col < CONSOLE_COLS && !is_space(end))
        end++;
    while (end > start && start % CONSOLE_COLS && !is_space(start - 1))
        start--;
    select(w, start, end);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    int start = mods & MOD_SHIFT ? from : place_at(x, y), held = 1;
    if (clicks == 2) {
        select_word(w, x, y);
        return;
    }
    selecting = 1;
    select(w, start, place_at(x, y));
    while (held) {
        held = mouse_held(w, &x, &y);
        select(w, start, place_at(x, y));
    }
    selecting = 0;
}

static int pointer(struct window *w, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    return BEAM;
}

/* Without the spaces at the ends of the rows. If a row is full to its last
 * cell, the line goes on in the next one. */
static void copy(void)
{
    char *text = malloc(3 * CELLS), *s = text, *end = text;
    if (!text) {
        complain("There isn't enough memory for the clipboard.");
        return;
    }
    for (int i = first(); i < last(); i++) {
        s += utf8_put(cell_char((unsigned char)cell(i)), s);
        if (!is_space(i)) {
            end = s;
        } else if ((i + 1) % CONSOLE_COLS == 0) {
            *end = '\n';
            s = ++end;
        }
    }
    while (end > text && end[-1] == '\n')
        end--;
    set_clipboard(text, (int)(end - text));
    free(text);
}

static int can(struct window *w, int command)
{
    (void)w;
    switch (command) {
    case DO_COPY:       return from != to;
    case DO_PASTE:      return clipboard != 0;
    case DO_SELECT_ALL: return 1;
    }
    return 0;
}

static void command(struct window *w, int command)
{
    switch (command) {
    case DO_COPY:
        copy();
        break;
    case DO_PASTE:
        look(w);                /* does it want marks now? */
        paste();
        break;
    case DO_SELECT_ALL:
        select(w, 0, CELLS);
        break;
    }
}

/* ---- the window --------------------------------------------------------- */

static void console(struct window *w)
{
    look(w);
    go_on_typing();
}

static void tick(struct window *w)
{
    if (w == active)
        redraw_cursor(w);
    go_on_typing();
}

static int closing(struct window *w)
{
    (void)w;
    stop_typing();
    from = to = 0;
    return 1;
}

static const struct window_kind kind = {
    .flags = ALL_KEYS, .draw = draw, .click = click, .key = key, .tick = tick,
    .console = console, .close = closing, .can = can, .command = command,
    .pointer = pointer,
};

void open_terminal(void)
{
    struct window *w;
    if (raise_window(&kind))
        return;
    w = open_window(&kind, "Terminal",
                    2 * MARGIN + CONSOLE_COLS * TERMINAL_WIDTH,
                    2 * MARGIN + CONSOLE_ROWS * TERMINAL_HEIGHT, 0);
    if (w)
        look(w);
}

void run_in_terminal(const char *command)
{
    char text[100];
    open_terminal();
    if (!raise_window(&kind))
        return;
    /* If a program has just ended, the shell needs a moment. */
    for (int i = 0; i < 30; i++) {
        look(active);
        if (view.idle && !waiting) {
            type(command);
            type("\n");
            return;
        }
        if (view.running[0]) {
            snprintf(text, sizeof(text), "%s is still running in the "
                     "Terminal. End it there first.", view.running);
            ask(NOTE, text, "OK");
            return;
        }
        sleep(1);
    }
    ask(NOTE, "Something has been typed in the Terminal. Finish that line, "
              "or delete it, and then try again.", "OK");
}
