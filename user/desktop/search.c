#include "desktop.h"
#include "disk.h"
#include "files.h"
#include "find.h"
#include "walk.h"

/*
 * Find in a folder: a window with all that has the word in its name or, if it
 * is a text, in there, in this folder and further down. It fills while the
 * search goes on in `run`, and closing it ends that.
 */

#define WIDTH  400
#define HEIGHT 169
#define ROW    13
#define NAME_X 24

#define PIECE  4096             /* of a file, in one go */

struct hit {
    char *path;
    unsigned when;
    int kind;                   /* its icon */
};

struct search {
    char word[WORD_SIZE], folder[PATH_SIZE];
    struct hit *hits;
    int count, room, selected;  /* or -1 */
    enum { GOES_ON, DONE, NO_ROOM } state;
    struct walk walk;
    int fd;                     /* the file that it is in, or -1 */
    int kept;                   /* so many bytes of its last piece wait for the
                                 * rest of their letter */
    struct finder finder;
    char piece[PIECE + 4];
};

/* ---- looking ------------------------------------------------------------ */

/* Does the word end somewhere in these n bytes? If not, *left of them are only
 * the beginning of a letter, which can't be if there is nothing more. */
static int is_in(struct finder *f, const char *s, int n, int more, int *left)
{
    while (n > 0) {
        uint32_t c = (unsigned char)*s;
        int length = 1;
        if (c >= 0x80 && !(length = utf8_get(s, (uint32_t)n, &c))) {
            if (more && utf8_rest((uint8_t)*s) >= n)
                break;                  /* the rest is in the next piece */
            length = 1;                 /* an old text, in windows-1252 */
            c = (unsigned char)*s;
        }
        if (find_letter(f, c, 0))
            return 1;
        s += length;
        n -= length;
    }
    *left = n;
    return 0;
}

/* This step is about something that has the word. */
static void add(struct window *w)
{
    struct search *s = w->data;
    const char *from = s->walk.path;
    int kind = s->walk.e.is_dir ? FOLDER : kind_by_name(last_name(from));
    size_t size = strlen(from) + 1;
    char *path = malloc(size);
    if (path && s->count == s->room) {
        void *more = realloc(s->hits,
                             (size_t)(s->room + 32) * sizeof(*s->hits));
        if (more) {
            s->hits = more;
            s->room += 32;
        }
    }
    if (!path || s->count == s->room) {
        free(path);
        s->state = NO_ROOM;
        return;
    }
    memcpy(path, from, size);
    if (!kind && (kind = kind_by_look(path)) < 0)
        kind = OTHER_FILE;
    s->hits[s->count++] = (struct hit){ path, time_of(&s->walk.e), kind };
    set_total(w, s->count * ROW + 4);
}

static void stop_reading(struct search *s)
{
    if (s->fd >= 0)
        close(s->fd);
    s->fd = -1;
}

/* The next file or folder. Most names tell whether it is a text. */
static void step(struct window *w)
{
    struct search *s = w->data;
    const char *path = s->walk.path;
    int left, kind = FOLDER;
    enum step step = next_step(&s->walk);
    if (step == LAST)
        s->state = DONE;
    if (!is_next(&s->walk))
        return;
    /* As in the window of the disk, the trash isn't a part of it. */
    if (step == INTO && same_path(path, TRASH)) {
        walk_past(&s->walk);
        return;
    }
    const char *name = last_name(path);
    if (step == A_FILE)
        kind = kind_by_name(name);
    find_begin(&s->finder, s->word, 0);
    if (is_in(&s->finder, name, (int)strlen(name), 0, &left)) {
        add(w);
    } else if (!kind || kind == TEXT_FILE || kind == BASIC_FILE ||
               kind == WEB_FILE || kind == SHEET_FILE) {
        s->fd = open(path, O_RDONLY);
        s->kept = 0;
        find_begin(&s->finder, s->word, 0);
    }
}

static void read_on(struct window *w)
{
    struct search *s = w->data;
    int n = read(s->fd, s->piece + s->kept, PIECE), i = 0;
    n = max(n, 0);
    while (i < n && s->piece[s->kept + i])      /* else it's no text */
        i++;
    int all = s->kept + n, more = n > 0;
    int found = i == n && is_in(&s->finder, s->piece, all, more, &s->kept);
    if (found)
        add(w);
    else if (more && i == n)
        memmove(s->piece, s->piece + all - s->kept, (size_t)s->kept);
    if (found || i < n || !more)
        stop_reading(s);
}

static unsigned run(struct window *w)
{
    struct search *s = w->data;
    int count = s->count;
    if (s->state != GOES_ON)
        return FOREVER;
    if (s->fd < 0)
        step(w);
    else
        read_on(w);
    forget();
    if (s->state != GOES_ON || s->count != count)
        redraw(w);
    return 0;
}

/* ---- the window --------------------------------------------------------- */

static void draw_header(struct window *w, int width)
{
    const struct search *s = w->data;
    char text[NAME_SIZE + 40];
    snprintf(text, sizeof(text), "%d item%s", s->count,
             s->count == 1 ? "" : "s");
    draw_text(SMALL, 8, 2, text, BLACK);
    snprintf(text, sizeof(text), "%sin %s", s->state == GOES_ON ? "Looking " :
             s->state == NO_ROOM ? "Not enough memory to look further " : "",
             name_of(s->folder));
    draw_text_in(SMALL, 90, 2, width - 98, text, BLACK, RIGHT);
    fill(0, w->kind->header - 3, width, 1, BLACK);
    fill(0, w->kind->header - 1, width, 1, BLACK);
}

/* Its name, the folder that it is in, and when it was changed last. */
static void draw(struct window *w)
{
    const struct search *s = w->data;
    char folder[PATH_SIZE];
    int date = w->w - DATE_W - 10, middle = (NAME_X + date) / 2;
    for (int i = w->scroll / ROW; i < s->count; i++) {
        const struct hit *h = &s->hits[i];
        int y = i * ROW + 3;
        if (y > w->scroll + w->h)
            break;
        draw_picture(&art[small_icon(h->kind)], 8,
                     y + 10 - art[small_icon(h->kind)].h, 0);
        draw_text_in(SMALL, NAME_X + 2, y, middle - NAME_X - 10,
                     last_name(h->path), BLACK, LEFT);
        folder_around(folder, h->path);
        draw_text_in(SMALL, middle, y, date - middle - 4,
                     folder[1] ? folder + 1 : name_of(folder), BLACK, LEFT);
        draw_date(date, y, h->when);
        if (i == s->selected)
            fill(4, y - 1, w->w - 8, ROW, INVERTED);
    }
}

static void select(struct window *w, int i)
{
    struct search *s = w->data;
    s->selected = i;
    if (i >= 0)
        scroll_into_view(w, i * ROW + 2, ROW);
    redraw(w);
}

static int can(struct window *w, int command)
{
    const struct search *s = w->data;
    return command == DO_OPEN && s->selected >= 0;
}

static void command(struct window *w, int command)
{
    const struct search *s = w->data;
    const struct hit *h = &s->hits[s->selected];
    char text[NAME_SIZE + 300];
    int ran = 0;
    (void)command;
    busy();
    if (open_thing(h->path, h->kind, LAST_VIEW, &ran))
        return;
    snprintf(text, sizeof(text), "“%s” can't be shown.\n%s",
             name_of(h->path), why());
    ask(CAUTION, text, "OK");
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    const struct search *s = w->data;
    int i = (y - 2) / ROW;
    (void)x;
    (void)mods;
    select(w, i < s->count ? i : -1);
    if (clicks == 2 && possible(DO_OPEN))
        do_command(DO_OPEN);
}

static void key(struct window *w, int key, const struct event *e)
{
    const struct search *s = w->data;
    int i = s->selected, page = w->h / ROW;
    (void)e;
    if (key == '\n' && possible(DO_OPEN))
        do_command(DO_OPEN);
    i = key == KEY_UP ? i - 1 : key == KEY_DOWN ? i + 1 :
        key == KEY_PAGE_UP ? i - page : key == KEY_PAGE_DOWN ? i + page :
        key == KEY_HOME ? 0 : key == KEY_END ? s->count : -2;
    if (key >= KEY_UP && s->count)
        select(w, limit(i, 0, s->count - 1));
}

static void resized(struct window *w)
{
    redraw(w);
}

static void let_go(struct window *w)
{
    struct search *s = w->data;
    stop_reading(s);
    while (s->count)
        free(s->hits[--s->count].path);
    free(s->hits);
    free(s);
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 300, .min_h = 64, .line = ROW,
    .header = 18, .draw = draw, .draw_header = draw_header, .click = click,
    .key = key, .run = run, .resized = resized, .close = let_go, .can = can,
    .command = command,
};

void search_folder(const char *folder, const char *word)
{
    char title[WORD_SIZE + 10];
    struct window *w = windows;
    /* There is one list for the same word and folder: a new one, as things may
     * have changed. */
    for (; w; w = w->below) {
        const struct search *old = w->data;
        if (w->kind == &kind && compare(old->word, word) == 0 &&
            same_path(old->folder, folder)) {
            close_window(w);
            break;
        }
    }
    struct search *s = malloc(sizeof(*s));
    if (!s) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(s, 0, sizeof(*s));
    snprintf(s->word, sizeof(s->word), "%s", word);
    snprintf(s->folder, sizeof(s->folder), "%s", folder);
    s->selected = s->fd = -1;
    walk_into(&s->walk, folder);
    snprintf(title, sizeof(title), "“%s”", word);
    if (!open_window(&kind, title, WIDTH, HEIGHT, s))
        free(s);
}
