#include "desktop.h"

/* A line to type in, and the clipboard. */

int caret;
char *clipboard;
int clipboard_size;

void set_clipboard(const char *text, int n)
{
    char *copy = malloc((size_t)n + 1);
    if (!copy) {
        complain("There isn't enough memory for the clipboard.");
        return;
    }
    memcpy(copy, text, (size_t)n);
    copy[n] = '\0';
    free(clipboard);
    clipboard = copy;
    clipboard_size = n;
}

static int first(const struct field *f)
{
    return f->from < f->to ? f->from : f->to;
}

static int last(const struct field *f)
{
    return f->from < f->to ? f->to : f->from;
}

/* Move the text so that the caret can be seen. */
static void show_caret(struct field *f)
{
    int x = bytes_width(f->font, f->text, f->to);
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
    f->from = f->hidden = 0;
    f->to = (int)strlen(f->text);
    show_caret(f);
}

void field_draw(const struct field *f)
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
    else if (caret)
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
    int y;
    do {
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
        redraw_part(w, f->r.x, f->r.y, f->r.w, f->r.h);
    } while (mouse_held(w, &x, &y) && clicks < 2);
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

static void paste(struct field *f)
{
    int n = 0;                          /* only the first line */
    while (n < clipboard_size && (unsigned char)clipboard[n] >= ' ')
        n++;
    if (n)
        replace(f, clipboard, n);
}

int field_key(struct field *f, int key, const struct event *e)
{
    int selected = f->from != f->to, to = f->to, moves = 0;
    if (e->mods & MOD_CTRL && key < ' ') {
        switch (key + 'A' - 1) {
        case 'A':
            f->from = 0;
            f->to = (int)strlen(f->text);
            break;
        case 'X':
        case 'C':
            if (selected)
                set_clipboard(f->text + first(f), last(f) - first(f));
            if (selected && key == 'X' - 'A' + 1)
                replace(f, "", 0);
            break;
        case 'V':
            paste(f);
            break;
        default:
            return 0;
        }
        show_caret(f);
        caret_now();
        return 1;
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
