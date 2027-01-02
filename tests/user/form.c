#include "desktop/desktop.h"

/* The desktop with this file in the place of the application for files. Its
 * window uses what the small applications have no use for: a scroll bar, a
 * size box, a line to type in, a menu of its own, and dialogs. For
 * test_desktop.py. */

#define LINES 40

static struct field name;
static char said[300] = "nothing";      /* the last answer */

static void draw(struct window *w)
{
    static const unsigned char blocks[] = "\xDB \xDB \xDB \xDB \xDB ";
    char line[16];
    field_draw(w, &name);
    draw_cells(150, 8, blocks, 10, CELL_BOLD);
    for (int i = 0; i < LINES; i++) {
        snprintf(line, sizeof(line), "Line %d.", i);
        draw_text(SMALL, 8, 24 + 12 * i, line, BLACK);
    }
}

static void draw_header(struct window *w, int width)
{
    (void)w;
    draw_text_in(SMALL, 8, 2, width - 60, said, BLACK, LEFT);
    if (caret)
        draw_text_in(SMALL, 0, 2, width - 8, "caret", BLACK, RIGHT);
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    if (inside(&name.r, x, y))
        field_click(w, &name, x, clicks, mods);
}

static void key(struct window *w, int key, const struct event *e)
{
    if (field_key(&name, key, e))
        redraw(w);
}

static int can(struct window *w, int command)
{
    (void)w;
    if (command >= DO_OWN && command < DO_WINDOW)
        return command == DO_OWN + 1 ? CHECKED : command != DO_OWN + 3;
    return command == DO_NEW || command == DO_OPEN || command == DO_SAVE ||
           command == DO_SAVE_AS || command == DO_GET_INFO ||
           command == DO_DUPLICATE || field_can(&name, command);
}

static void command(struct window *w, int command)
{
    char text[800] = "";
    switch (command) {
    case DO_NEW:
        snprintf(said, sizeof(said), "answer %d",
                 ask(CAUTION, "Is this a question?", "Yes|No|Cancel"));
        break;
    case DO_OPEN:               /* what the windows for files do */
        switch (ask_text(NOTE, "What?", text, 256,
                         "Text|Program|Moved|Gone|Cancel")) {
        case 0:
            open_document(text);
            return;
        case 1:
            run_in_terminal(text);
            return;
        case 2:                 /* a colon between the two paths */
            for (char *to = text; *to; to++)
                if (*to == ':') {
                    *to = 0;
                    path_changed(text, to + 1);
                    break;
                }
            return;
        case 3:
            path_changed(text, 0);
            return;
        }
        break;
    case DO_SAVE:
        memset(text, 'i', 90);
        snprintf(text + 90, 20, " the end");
        set_title(w, text);
        break;
    case DO_SAVE_AS:
        snprintf(text, sizeof(text), "%s", "A name that takes more room than "
                 "there is in the dialog");
        int answer = ask_text(NOTE, "Under which name?", text, 100,
                              "Save|Cancel");
        snprintf(said, sizeof(said), "answer %d: %s", answer, text);
        break;
    case DO_DUPLICATE: {        /* move a long text to the clipboard */
        struct reader r;
        int fd = open("/clipboard", O_RDONLY), n = 0, c;
        char *all = malloc(1000000);
        reader_init(&r, fd);
        while (all && n < 1000000 && (c = read_byte(&r)) >= 0)
            all[n++] = (char)c;
        close(fd);
        remove("/clipboard");
        set_clipboard(all, n);
        free(all);
        break;
    }
    case DO_GET_INFO:
        for (int i = 0; i < 130; i++)
            memcpy(text + 6 * i, i ? "words " : "Many  ", 7);
        ask(STOP, text, "Good|Bad");
        break;
    default:
        if (command >= DO_OWN && command < DO_WINDOW)
            snprintf(said, sizeof(said), "own %d", command - DO_OWN);
        else
            field_command(&name, command);
    }
    redraw(w);
}

static int own_menu(struct window *w, int row, struct own_item *item)
{
    static const struct own_item items[] = {
        { "First", 'B' }, { "Second", 0 }, { 0, 0 }, { "Grey", 'H' },
        { "A name that is too long to be seen as a whole in a menu", 0 },
    };
    (void)w;
    *item = items[row];
    return sizeof(items) / sizeof(items[0]);
}

/* Each line has its number, so a word is there once or never. */
static int find(struct window *w, const char *word)
{
    static int found = -1;
    char line[16];
    for (int i = 0; i < LINES; i++) {
        snprintf(line, sizeof(line), "Line %d.", i);
        if (strcmp(line, word) != 0)
            continue;
        if (i == found)
            return FOUND_SAME;
        found = i;
        snprintf(said, sizeof(said), "found %d", i);
        scroll_into_view(w, 24 + 12 * i, 12);
        redraw(w);
        return FOUND;
    }
    return NOT_FOUND;
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 100, .min_h = 64, .line = 12,
    .header = 15, .draw = draw, .draw_header = draw_header, .click = click,
    .key = key, .tick = redraw, .can = can, .command = command,
    .menu_name = "Own", .menu = own_menu, .find = find,
};

void open_directory(const char *path)
{
    static const struct rect place = { 8, 8, 80, 11 };
    field_init(&name, SMALL, &place, "a name that is longer than its field",
               60);
    snprintf(said, sizeof(said), "opened %s", path);
    set_total(open_window(&kind, "Form", 420, 130, 0), 24 + 12 * LINES);
}

void empty_trash(void)
{
    remove(TRASH);
    complain("The trash can't be emptied.");
}
