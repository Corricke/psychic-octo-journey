#include "desktop.h"

/* A line to type in, and the clipboard. */

int caret;
char *clipboard;
int clipboard_size;
unsigned clipboard_number;
struct bitmap clipped;

static void empty_clipboard(void)
{
    clipboard_number++;
    free(clipboard);
    free(clipped.words);
    clipboard = 0;
    clipboard_size = 0;
    clipped.words = 0;
}

void clip_picture(const struct bitmap *b)
{
    empty_clipboard();
    clipped = *b;
}

int set_clipboard(const char *text, int n)
{
    char *copy = malloc((size_t)n + 1);
    if (!copy) {
        complain("There isn't enough memory for the clipboard.");
        return 0;
    }
    memcpy(copy, text, (size_t)n);
    copy[n] = '\0';
    empty_clipboard();
    clipboard = copy;
    clipboard_size = n;
    return 1;
}

static int first(const struct field *f)
{
    return f->from < f->to ? f->from : f->to;
}

static int last(const struct field *f)
{
    return f->from < f->to ? f->to : f->from;
}

/* Move the text so that the caret can be seen, but not further to the left
 * than it takes to see its end. */
static void show_caret(struct field *f)
{
    int x = bytes_width(f->font, f->text, f->to);
    int most = text_width(f->font, f->text) - f->r.w + 1;
    if (f->hidden > most)
        f->hidden = most > 0 ? most : 0;
    if (x < f->hidden)
        f->hidden = x;
    if (x > f->hidden + f->r.w - 1)
        f->hidden = x - f->r.w + 1;
}

void field_init(struct field *f, int font, const struct rect *r,
                const char *text, int size)
{
    if (size > (int)sizeof(f->text))
        size = sizeof(f->text);
    f->font = font;
    f->r = *r;
    f->size = size;
    snprintf(f->text, (size_t)size, "%s", text);
    f->from = f->hidden = f->in_header = 0;
    f->to = (int)strlen(f->text);
    show_caret(f);
}

void field_draw(const struct window *w, const struct field *f)
{
    int x = f->r.x + 1 - f->hidden, height = line_height(f->font);
    int y = f->r.y + (f->r.h - height) / 2;
    int from = bytes_width(f->font, f->text, first(f));
    int to = bytes_width(f->font, f->text, last(f));
    struct rect before = clip_to(&f->r);
    draw_text(f->font, x, y, f->text, BLACK);
    /* Each character has a free dot at the right, where the caret goes. */
    if (from != to)
        fill(x + from - 1, f->r.y, to - from + 1, f->r.h, INVERTED);
    else if (w == active ? caret : f->stays)
        fill(x + to - 1, f->r.y, 1, f->r.h, BLACK);
    clip_back(&before);
}

/* Is it part of a word, for a double click? */
static int in_word(char c)
{
    return (c >= '0' && c <= '9') || (lower(c) >= 'a' && lower(c) <= 'z') ||
           c & 0x80;
}

void field_click(struct window *w, struct field *f, int x, int clicks,
                 int mods)
{
    int y, held = clicks < 2;
    for (;;) {
        f->to = byte_at(f->font, f->text, (int)strlen(f->text),
                        x - f->r.x - 1 + f->hidden);
        if (clicks == 2) {
            for (f->from = f->to; f->from > 0; f->from--)
                if (!in_word(f->text[f->from - 1]))
                    break;
            while (in_word(f->text[f->to]))
                f->to++;
        } else if (!(mods & MOD_SHIFT)) {
            f->from = f->to;
            mods |= MOD_SHIFT;          /* what follows selects */
        }
        show_caret(f);
        caret_now();
        if (f->in_header)
            redraw_header(w, &f->r);
        else
            redraw_part(w, f->r.x, f->r.y, f->r.w, f->r.h);
        if (!held)
            break;
        held = mouse_held(w, &x, &y);   /* where it was let go counts, too */
    }
}

/* Put n bytes in the place of what is selected. */
static void replace(struct field *f, const char *text, int n)
{
    int from = first(f), to = last(f), length = (int)strlen(f->text);
    if (length - (to - from) + n >= f->size)
        return;
    memmove(f->text + from + n, f->text + to, (size_t)(length - to + 1));
    memcpy(f->text + from, text, (size_t)n);
    f->from = f->to = from + n;
}

/* The next place between two characters, to the left or to the right. */
static int neighbour(const struct field *f, int at, int step)
{
    int length = (int)strlen(f->text);
    do
        at += step;
    while (at > 0 && at < length && (f->text[at] & 0xC0) == 0x80);
    return at < 0 ? 0 : at > length ? length : at;
}

void field_put(struct field *f, const char *text)
{
    replace(f, text, (int)strlen(text));
    show_caret(f);
}

static void paste(struct field *f)
{
    int n = 0;                          /* only the first line */
    while (n < clipboard_size && (unsigned char)clipboard[n] >= ' ')
        n++;
    if (n)
        replace(f, clipboard, n);
}

int field_can(const struct field *f, int command)
{
    switch (command) {
    case DO_CUT:
    case DO_COPY:       return f->from != f->to;
    case DO_PASTE:      return clipboard != 0;
    case DO_SELECT_ALL: return 1;
    }
    return 0;
}

void field_command(struct field *f, int command)
{
    if (!field_can(f, command))
        return;
    if (command == DO_SELECT_ALL) {
        f->from = 0;
        f->to = (int)strlen(f->text);
    } else if (command == DO_PASTE) {
        paste(f);
    } else if (set_clipboard(f->text + first(f), last(f) - first(f)) &&
               command == DO_CUT) {
        replace(f, "", 0);
    }
    show_caret(f);
    caret_now();
}

int field_key(struct field *f, int key, const struct event *e)
{
    int selected = f->from != f->to, to = f->to, moves = 0;
    if (e->mods & MOD_CTRL && key < ' ') {      /* only in dialogs */
        char letter = (char)(key + 'A' - 1);
        int command = letter == 'X' ? DO_CUT : letter == 'C' ? DO_COPY :
                      letter == 'V' ? DO_PASTE :
                      letter == 'A' ? DO_SELECT_ALL : DO_NOTHING;
        field_command(f, command);
        return command != DO_NOTHING;
    }

    switch (key) {
    case KEY_LEFT:
    case KEY_RIGHT:
        moves = 1;
        if (selected && !(e->mods & MOD_SHIFT))
            to = key == KEY_LEFT ? first(f) : last(f);
        else
            to = neighbour(f, to, key == KEY_LEFT ? -1 : 1);
        break;
    case KEY_HOME:
    case KEY_END:
        moves = 1;
        to = key == KEY_HOME ? 0 : (int)strlen(f->text);
        break;
    case '\b':
    case KEY_DELETE:
        if (!selected)
            f->from = neighbour(f, to, key == '\b' ? -1 : 1);
        replace(f, "", 0);
        break;
    default:
        if (key < ' ' || key >= KEY_UP)
            return 0;
        replace(f, e->key, (int)strlen(e->key));
    }
    if (moves) {
        f->to = to;
        if (!(e->mods & MOD_SHIFT))
            f->from = to;
    }
    show_caret(f);
    caret_now();
    return 1;
}
