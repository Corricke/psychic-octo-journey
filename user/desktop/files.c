#include "desktop.h"
#include "disk.h"
#include "files.h"
#include "undo.h"

/* The windows for files: one for each folder. disk.c does the work on the
 * disk, and undo.c knows how to take the last of it back. */

#define WIDTH   344             /* of a new window */
#define HEIGHT  188
#define HEADER  18

/* as Icons: each one in the middle of its cell. as List: one in a row. */
#define EDGE    4               /* at the left */
#define TOP     6
#define CELL_W  84
#define CELL_H  52
#define ROW     13

#define FIELD_W 150             /* at most, for a new name under an icon */
#define AT_ONCE 20              /* so many things can be opened together */

struct item {
    unsigned name;              /* where it begins in the list's names */
    unsigned size;
    unsigned when;              /* last changed, see time_of */
    unsigned char is_folder;
    unsigned char kind;         /* its icon; 0 before anybody wanted to know */
    unsigned char selected, before;     /* before: see drag_frame */
};

/* What is in a folder, in order: see place_in. */
struct list {
    int by_date;
    struct item *items;
    char *names;                /* one after another */
    int count, room;            /* and for how many there is memory */
    unsigned used, names_room;
};

struct folder {
    char path[PATH_SIZE];
    struct list list;
    enum { ICONS, LIST, BY_DATE } view;
    int last;                   /* the item that was selected last, or -1 */
    int renaming;               /* the item that has the field, or -1 */
    int is_new;                 /* a folder that gets its first name there */
    struct field field;
    int tried;                  /* its new name wasn't possible */
    unsigned rename_at;         /* if nothing else happens until then; or 0 */
    char typed[64];             /* the beginning of a name, see typed_name */
    unsigned typed_at;
    unsigned seen;              /* machine.disk_changes when it was read */
    int no_room;                /* for reading it again: each tick tries it */
};

static const struct window_kind kind;

static struct folder *folder_of(const struct window *w)
{
    return w->data;
}

/* As it was when the windows were read last. */
static struct machine disk;

static int last_view = -1;      /* that was chosen, for new windows; -1 before
                                 * anybody has looked into the settings */

/* Nothing may be read again now, because somebody uses the lists. */
static int hands_off;

/* What is being dragged: from which window, or null, and what it is over: a
 * window, and a folder in it or -1. */
static struct {
    struct window *from, *w;
    int item;
} over;

/* For each window with files. */
#define EACH_WINDOW(w) \
    for (struct window *w = windows; w; w = w->below) \
        if (w->kind == &kind)

/* ---- lists -------------------------------------------------------------- */

static const char *name_in(const struct list *l, int i)
{
    return l->names + l->items[i].name;
}

/* In rows, one below the other? */
static int in_rows(const struct folder *f)
{
    return f->view != ICONS;
}

/* The place of this name in the list, or where it belongs. Folders come
 * first, and small and capital letters only count between names that are the
 * same otherwise. But by date, all that only counts for what has the same:
 * the newest comes first. */
static int place_in(const struct list *l, int is_folder, const char *name,
                    unsigned when)
{
    int low = 0, high = l->count;
    while (low < high) {
        int i = (low + high) / 2, by = 0;
        if (l->by_date)
            by = (l->items[i].when < when) - (l->items[i].when > when);
        if (!by)
            by = is_folder - l->items[i].is_folder;
        if (!by)
            by = compare(name_in(l, i), name);
        if (!by)
            by = strcmp(name_in(l, i), name);
        if (by < 0)
            low = i + 1;
        else
            high = i;
    }
    return low;
}

static int find_in(const struct list *l, int is_folder, const char *name)
{
    int i = 0;
    if (!l->by_date)
        i = place_in(l, is_folder, name, 0);
    else                                /* nobody knows its date here */
        while (i < l->count && (l->items[i].is_folder != is_folder ||
                                strcmp(name_in(l, i), name) != 0))
            i++;
    return i < l->count && l->items[i].is_folder == is_folder &&
           strcmp(name_in(l, i), name) == 0 ? i : -1;
}

static void free_list(struct list *l)
{
    free(l->items);
    free(l->names);
    memset(l, 0, sizeof(*l));
}

/* As on the disk, where seconds have steps of two and years begin in 1980. So
 * all of it fits, and the later one is the larger one. */
unsigned time_of(const struct dir_entry *e)
{
    return (unsigned)(e->year - 1980) << 25 | (unsigned)e->month << 21 |
           (unsigned)e->day << 16 | (unsigned)e->hour << 11 |
           (unsigned)e->minute << 5 | (unsigned)e->second / 2;
}

/* Null if there isn't enough memory. */
static struct item *add_to(struct list *l, const struct dir_entry *e)
{
    unsigned length = strlen(e->name) + 1;
    if (l->count == l->room) {
        int room = 2 * l->room + 16;
        void *more = realloc(l->items, (size_t)room * sizeof(struct item));
        if (!more)
            return 0;
        l->items = more;
        l->room = room;
    }
    if (l->used + length > l->names_room) {
        unsigned room = 2 * l->names_room + 512;
        void *more = realloc(l->names, room);
        if (!more)
            return 0;
        l->names = more;
        l->names_room = room;
    }

    int at = place_in(l, e->is_dir, e->name, time_of(e));
    struct item *item = &l->items[at];
    memmove(item + 1, item, (size_t)(l->count - at) * sizeof(*item));
    l->count++;
    memset(item, 0, sizeof(*item));
    item->name = l->used;
    memcpy(l->names + l->used, e->name, length);
    l->used += length;
    item->size = e->size;
    item->when = time_of(e);
    item->is_folder = (unsigned char)e->is_dir;
    item->kind = (unsigned char)(e->is_dir ? FOLDER : kind_by_name(e->name));
    return item;
}

/* Read what is in the folder now. Returns 1; or 0 and leaves the list as it
 * was, if that isn't possible; or -1 if the folder is gone. */
static int read_folder(struct folder *f)
{
    static struct dir_entry e;
    struct list new = { .by_date = f->view == BY_DATE }, *old = &f->list;
    unsigned pos = 0;
    int got;
    f->no_room = 0;
    while ((got = list_dir(f->path, &pos, &e)) == 1) {
        /* The trash is on the ground, not in the window of the disk. */
        if (is_dots(e.name) || (e.is_dir && !f->path[1] &&
                                compare(e.name, name_of(TRASH)) == 0))
            continue;
        struct item *item = add_to(&new, &e);
        if (!item) {
            free_list(&new);
            f->no_room = 1;
            return no_memory();
        }
        int i = find_in(old, e.is_dir, e.name);
        if (i < 0)
            continue;
        item->selected = old->items[i].selected;
        /* Somebody has looked into it, and it is still the same. */
        if (item->size == old->items[i].size &&
            item->when == old->items[i].when)
            item->kind = old->items[i].kind;
    }
    if (got < 0) {
        free_list(&new);
        if (folder_exists(f->path))
            return 0;
        /* The trash has a window even before there is something in it. */
        if (compare(f->path, TRASH) != 0)
            return -1;
    }
    if (f->last >= 0)
        f->last = find_in(&new, old->items[f->last].is_folder,
                          name_in(old, f->last));
    free_list(old);
    *old = new;
    return 1;
}

/* In the other order. Returns where the item is then that was at `last`. */
static int sort(struct list *l, int by_date, int last)
{
    int n = l->count;
    unsigned name = last < 0 ? 0 : l->items[last].name;
    l->by_date = by_date;
    for (l->count = 0; l->count < n; l->count++) {
        struct item item = l->items[l->count];
        int at = place_in(l, item.is_folder, l->names + item.name, item.when);
        memmove(l->items + at + 1, l->items + at,
                (size_t)(l->count - at) * sizeof(item));
        l->items[at] = item;
    }
    for (int i = 0; i < n && last >= 0; i++)
        if (l->items[i].name == name)
            return i;
    return -1;
}

static int is_open(const char *path)
{
    EACH_WINDOW(w)
        if (same_path(folder_of(w)->path, path))
            return 1;
    return 0;
}

/* The item's icon. Only looking inside tells what some files are. */
static int icon_of(struct folder *f, int i)
{
    static char path[PATH_SIZE];
    struct item *item = &f->list.items[i];
    int joined = join(path, f->path, name_in(&f->list, i));
    if (item->is_folder)
        return joined && is_open(path) ? OPEN_FOLDER : FOLDER;
    if (!item->kind) {
        /* Many large ones would take long. */
        int look = joined && item->size <= 65536 ? kind_by_look(path) : -1;
        item->kind = (unsigned char)(look < 0 ? OTHER_FILE : look);
    }
    return item->kind;
}

/* The same for the large icons, where some programs have one of their own. */
static int large_icon_of(struct folder *f, int i)
{
    static const struct {
        const char *name;
        int icon;
    } known[] = {
        { "snake.elf", SNAKE }, { "blocks.elf", BLOCKS },
        { "calc.elf", CALC }, { "edit.elf", EDIT },
    };
    int icon = icon_of(f, i);
    for (int k = 0; k < 4 && icon == PROGRAM; k++)
        if (same_path(name_in(&f->list, i), known[k].name))
            icon = known[k].icon;
    return icon;
}

/* ---- where things are --------------------------------------------------- */

static int columns(const struct window *w)
{
    const struct folder *f = w->data;
    return in_rows(f) ? 1 : limit((w->w - EDGE) / CELL_W, 1, 100);
}

/* The place that an item has for itself. */
static struct rect cell(const struct window *w, int i)
{
    const struct folder *f = w->data;
    if (in_rows(f))
        return (struct rect){ 0, i * ROW + 2, w->w, ROW };
    return (struct rect){ EDGE + i % columns(w) * CELL_W,
                          TOP + i / columns(w) * CELL_H, CELL_W, CELL_H };
}

static int height(const struct window *w)
{
    const struct folder *f = w->data;
    struct rect r = cell(w, f->list.count - 1);
    return f->list.count ? r.y + r.h + 2 : 0;
}

/* In a list: a column for the name, one for the size and one for the date,
 * as long as there is room for them. Where each of them ends. */
#define NAME_X 24
#define SIZE_W 44
static void list_columns(const struct window *w, int *name, int *size)
{
    *size = w->w - DATE_W - 22;
    if (*size - SIZE_W < NAME_X + 90)
        *size = w->w - 8;       /* no dates */
    *name = *size - SIZE_W - 8;
}

/* The icon and the name of an item: that is where it can be clicked. */
static void parts(const struct window *w, int i, struct rect *icon,
                  struct rect *name)
{
    const struct folder *f = w->data;
    struct rect r = cell(w, i);
    int width = text_width(SMALL, name_in(&f->list, i)) + 3, end, size;
    if (in_rows(f)) {
        list_columns(w, &end, &size);
        *icon = (struct rect){ r.x + 6, r.y, NAME_X - 6, ROW };
        *name = (struct rect){ NAME_X, r.y, limit(width, 0, end - NAME_X),
                               ROW };
    } else {
        width = limit(width, 0, ICON_NAME_WIDTH);
        r.x += (CELL_W - 32) / 2;
        *icon = (struct rect){ r.x, r.y, 32, 33 };
        *name = (struct rect){ r.x + 16 - width / 2, r.y + 33, width,
                               SMALL_HEIGHT };
    }
}

/* The item there, or -1. In a list, a selected one is inverted from side to
 * side, so all of its row belongs to it, and for some purposes that of any
 * item does. */
static int item_at(const struct window *w, int x, int y, int in_row)
{
    const struct folder *f = w->data;
    for (int i = 0; i < f->list.count; i++) {
        struct rect icon, name, row = cell(w, i);
        parts(w, i, &icon, &name);
        if (inside(&icon, x, y) || inside(&name, x, y) ||
            (in_rows(f) && (in_row || f->list.items[i].selected) &&
             inside(&row, x, y)))
            return i;
    }
    return -1;
}

/* ---- drawing ------------------------------------------------------------ */

static void draw_header(struct window *w, int width)
{
    const struct folder *f = w->data;
    char text[40], size[24];
    if (f->no_room) {
        draw_text_in(SMALL, 8, 2, width - 16, "Not enough memory to show "
                     "what has changed", BLACK, LEFT);
    } else {
        snprintf(text, sizeof(text), "%d item%s", f->list.count,
                 f->list.count == 1 ? "" : "s");
        draw_text(SMALL, 8, 2, text, BLACK);
    }
    if (disk.disk_free <= disk.disk_total && !f->no_room) {
        size_text(size, disk.disk_total - disk.disk_free);
        snprintf(text, sizeof(text), "%s used", size);
        draw_text_in(SMALL, 0, 2, width, text, BLACK, CENTER);
        size_text(size, disk.disk_free);
        snprintf(text, sizeof(text), "%s free", size);
        draw_text_in(SMALL, 0, 2, width - 8, text, BLACK, RIGHT);
    }
    fill(0, HEADER - 3, width, 1, BLACK);
    fill(0, HEADER - 1, width, 1, BLACK);
    if (over.w == w && over.item < 0)
        fill(0, 0, width, HEADER - 3, INVERTED);
}

/* The parts of a date; all "" if it isn't one. */
struct date {
    char day[4];
    const char *month;
    char year[8], time[8];
};

static void split_date(struct date *d, unsigned when)
{
    unsigned month = when >> 21 & 15, day = when >> 16 & 31;
    unsigned minute = when >> 5 & 63;
    memset(d, 0, sizeof(*d));
    d->month = "";
    if (month < 1 || month > 12 || !day)
        return;
    d->month = month_names[month - 1];
    snprintf(d->day, sizeof(d->day), "%u", day);
    snprintf(d->year, sizeof(d->year), "%u", 1980 + (when >> 25));
    snprintf(d->time, sizeof(d->time), "%u:%u%u", when >> 11 & 31, minute / 10,
             minute % 10);
}

void draw_date(int x, int y, unsigned when)
{
    struct date d;
    split_date(&d, when);
    draw_text_in(SMALL, x, y, 12, d.day, BLACK, RIGHT);
    draw_text(SMALL, x + 16, y, d.month, BLACK);
    draw_text(SMALL, x + 37, y, d.year, BLACK);
    draw_text_in(SMALL, x, y, DATE_W, d.time, BLACK, RIGHT);
}

int small_icon(int icon)
{
    static const unsigned char small[] = {
        [FOLDER] = SMALL_FOLDER, [OPEN_FOLDER] = SMALL_FOLDER,
        [TEXT_FILE] = SMALL_TEXT_FILE, [BASIC_FILE] = SMALL_BASIC_FILE,
        [PICTURE_FILE] = SMALL_PICTURE_FILE,
        [WEB_PICTURE] = SMALL_PICTURE_FILE, [WEB_FILE] = SMALL_WEB_FILE,
        [PDF_FILE] = SMALL_PDF_FILE, [SHEET_FILE] = SMALL_SHEET_FILE,
        [PROGRAM] = SMALL_PROGRAM, [OTHER_FILE] = SMALL_OTHER_FILE,
    };
    return small[icon];
}

static void draw_row_of(struct window *w, int i, int inverted)
{
    struct folder *f = w->data;
    const struct item *item = &f->list.items[i];
    struct rect r = cell(w, i);
    int icon = small_icon(icon_of(f, i)), end, size, y = r.y + 1;
    char text[24];
    draw_picture(&art[icon], 8, y + 10 - art[icon].h, 0);
    list_columns(w, &end, &size);
    if (i != f->renaming)
        draw_text_in(SMALL, NAME_X + 2, y, end - NAME_X - 2,
                     name_in(&f->list, i), BLACK, LEFT);
    size_text(text, in_kib(item->size));
    draw_text_in(SMALL, 0, y, size, item->is_folder ? "–" : text, BLACK,
                 RIGHT);
    if (size < w->w - DATE_W)
        draw_date(w->w - DATE_W - 10, y, item->when);
    if (inverted)
        fill(4, r.y, w->w - 8, r.h, INVERTED);
}

static void draw(struct window *w)
{
    struct folder *f = w->data;
    /* What is selected elsewhere would look like the target of a drag. */
    const struct window *holder = over.from ? over.from : w;
    for (int i = 0; i < f->list.count; i++) {
        struct rect r = cell(w, i);
        int inverted = (f->list.items[i].selected && w == holder) ||
                       (over.w == w && over.item == i);
        if (!is_seen(r.x, r.y, r.w, r.h))
            continue;
        if (in_rows(f))
            draw_row_of(w, i, inverted && i != f->renaming);
        else
            draw_icon(large_icon_of(f, i), r.x + (CELL_W - 32) / 2, r.y,
                      i == f->renaming ? "" : name_in(&f->list, i), inverted);
    }
    if (f->renaming >= 0) {
        struct rect r = f->field.r;
        fill(r.x - 2, r.y - 1, r.w + 4, r.h + 2, WHITE);
        frame(r.x - 2, r.y - 1, r.w + 4, r.h + 2);
        field_draw(w, &f->field);
    }
}

/* ---- reading them again ------------------------------------------------- */

/* How much is free? All windows show it. */
static void look_at_disk(void)
{
    machine_info(&disk);
    EACH_WINDOW(w)
        redraw(w);
}

static int read_again(struct window *w)
{
    struct folder *f = w->data;
    look_at_disk();
    int got = read_folder(f);
    if (got >= 0)               /* else the next tick tries it again */
        f->seen = disk.disk_changes;
    set_total(w, height(w));
    redraw_menu();              /* what was selected may be gone */
    return got;
}

/* After a change. A window whose folder is gone closes in the next tick. */
static void update(void)
{
    EACH_WINDOW(w)
        if (folder_of(w)->renaming < 0)
            read_again(w);
    look_into_bin();
}

/* ---- what is selected --------------------------------------------------- */

static int count_selected(const struct folder *f)
{
    int n = 0;
    for (int i = 0; i < f->list.count; i++)
        n += f->list.items[i].selected;
    return n;
}

static void select_all(struct window *w, int on)
{
    struct folder *f = w->data;
    for (int i = 0; i < f->list.count; i++)
        f->list.items[i].selected = (unsigned char)on;
    redraw(w);
}

static void select_only(struct window *w, int i)
{
    struct folder *f = w->data;
    select_all(w, 0);
    f->list.items[i].selected = 1;
    f->last = i;
}

static int first_selected(const struct folder *f)
{
    int i = 0;
    while (!f->list.items[i].selected)
        i++;
    return i;
}

/* Not for a click: what the mouse is on must stay there. */
static void show_item(struct window *w, int i)
{
    struct rect r = cell(w, i);
    scroll_into_view(w, r.y, r.h);
}

/*
 * The paths of all that is selected, with the kind of each before it, one
 * after another. So the list may change while something is done with them.
 * Null if there isn't enough memory.
 */
static char *selection(struct window *w)
{
    const struct folder *f = w->data;
    const char *folder = f->path[1] ? f->path : "";
    size_t room = 1;
    for (int i = 0; i < f->list.count; i++)
        if (f->list.items[i].selected)
            room += strlen(folder) + strlen(name_in(&f->list, i)) + 3;
    char *all = malloc(room), *p = all;
    if (!all) {
        ask(STOP, "There isn't enough memory for that.", "OK");
        return 0;
    }
    for (int i = 0; i < f->list.count; i++) {
        const struct item *item = &f->list.items[i];
        if (item->selected) {
            snprintf(p, room, "%c%s/%s", item->kind ? item->kind : OTHER_FILE,
                     folder, name_in(&f->list, i));
            size_t one = strlen(p) + 1;
            p += one;
            room -= one;
        }
    }
    *p = '\0';
    return all;
}

/* For each one in there: p[0] is its kind, and p + 1 its path. */
#define EACH_PATH(p, all) for (const char *p = all; *p; p += strlen(p) + 1)

/* What couldn't be done with them, in one dialog. */
static void show_report(const struct report *r, const char *done)
{
    char text[600], more[40] = "", rest[80] = "";
    if (!r->failed)
        return;
    if (r->failed > 1)
        snprintf(more, sizeof(more), " and %d more", r->failed - 1);
    if (r->done)
        snprintf(rest, sizeof(rest), "\n%d other%s been %s.", r->done,
                 r->done == 1 ? " has" : "s have", done);
    snprintf(text, sizeof(text), "“%s”%s can't be %s.\n%s%s", r->name, more,
             done, r->why, rest);
    ask(CAUTION, text, "OK");
}

/* ---- work that takes long ----------------------------------------------- */

/* "Copying “letters”", or "Copying 3 items". */
static const char *saying(const char *doing, int n, const char *name)
{
    static char text[NAME_SIZE + 40];
    if (n == 1)
        snprintf(text, sizeof(text), "%s “%s”", doing, name);
    else
        snprintf(text, sizeof(text), "%s %d items", doing, n);
    return text;
}

/* Until end_work, no folder is read again: the work uses the lists, and it
 * would take longer. */
static void begin_work(int icon, const char *text, int all)
{
    hands_off++;
    work_begins(icon, text, all);
}

static int end_work(void)
{
    int stopped = work_ends();
    hands_off--;
    return stopped;
}

/* ---- moving, copying and deleting --------------------------------------- */

/* Something has another path now: for the documents, and for the windows
 * here. */
static void moved(const char *from, const char *to)
{
    path_changed(from, to);
    EACH_WINDOW(w) {
        struct folder *f = w->data;
        if (follow(f->path, from, to))
            set_title(w, name_of(f->path));
    }
}

/* What the system needs is easily thrown away. Null for everything else. The
 * answer for Enter is no. */
static const char *warning(const char *path)
{
    if (compare(path, "/bin") == 0)
        return "OctoOS looks for its programs in “bin”. Without that, hardly "
               "anything works any more. Go on anyway?";
    if (compare(path, "/bin/desktop.elf") == 0)
        return "Without “desktop.elf” in its place there will be no windows "
               "after the next start. Go on anyway?";
    return 0;
}

static int is_sure(const char *path)
{
    const char *text = warning(path);
    return !text || ask(CAUTION, text, "Cancel|Go On") == 1;
}

/* The trash needs a little room on the disk, and to make some may be just
 * what the user wants. But Undo (all is null) never deletes anything. */
static int trash_is_there(const char *all, int n)
{
    char text[400], what[NAME_SIZE + 10];
    if (folder_exists(TRASH) == 1 || make_folder(TRASH))
        return 1;
    look_at_disk();
    if (!all || disk.disk_free) {
        snprintf(text, sizeof(text), "There is no trash, and none can be "
                 "made.\n%s", why());
        ask(STOP, text, "OK");
        return 0;
    }
    if (n == 1)
        snprintf(what, sizeof(what), "“%s”", name_of(all + 1));
    else
        snprintf(what, sizeof(what), "these %d items", n);
    snprintf(text, sizeof(text), "The disk is full, so there is no room for a "
             "trash. Delete %s for good instead?", what);
    if (ask(CAUTION, text, "Cancel|Delete") == 1) {
        struct report r = { 0 };
        begin_work(FULL_BIN, saying("Deleting", n, name_of(all + 1)), 0);
        EACH_PATH(p, all)
            if (delete_all(p + 1, *p == FOLDER, &r, work_goes_on) < 0)
                break;
        end_work();
        if (r.done)
            forget_deeds();     /* what came before isn't the last any more */
        update();
        show_report(&r, "deleted");
    }
    return 0;
}

static void move_to(const char *folder, struct window *w)
{
    static char to[PATH_SIZE];
    struct report r = { 0 };
    char *all = selection(w);
    int trash = compare(folder, TRASH) == 0, go = all != 0;
    int n = count_selected(w->data);
    if (go)
        EACH_PATH(p, all)
            go = go && is_sure(p + 1);
    if (go && trash)
        go = trash_is_there(all, n);
    if (go) {
        begin_work(trash ? FULL_BIN : FOLDER,
                   saying("Moving", n, name_of(all + 1)), n);
        new_step();
        EACH_PATH(p, all) {
            if (!work_goes_on(p + 1, 1))
                break;
            int ok = move_into(folder, p + 1, *p == FOLDER, to);
            if (ok) {
                struct deed *d = add_deed(MOVED, p + 1, to, *p == FOLDER);
                if (d)
                    d->is_short = ok == 2;
                moved(p + 1, to);
            }
            add_to_report(&r, p + 1, ok);
        }
        end_work();
        update();
        show_report(&r, trash ? "moved to the trash" : "moved");
    }
    free(all);
}

/* 1, 0 if that isn't possible, or -1 if it was stopped. Nothing is left of a
 * copy that isn't complete. */
static int copy_item(const char *path, const char *to, const struct item *item)
{
    if (!item->is_folder)
        return copy_file(path, to, item->size, 1, work_goes_on);
    int ok = copy_folder(path, to, work_goes_on);
    if (ok <= 0) {
        work_says("Removing the unfinished copy", 0);
        if (!take_back(work_goes_on))
            ok = 0;
    }
    return ok;
}

/* Instead of what was selected. */
static void select_these(struct window *w, const struct list *these)
{
    struct folder *f = w->data;
    select_all(w, 0);
    for (int i = f->list.count - 1; i >= 0; i--) {
        struct item *item = &f->list.items[i];
        if (find_in(these, item->is_folder, name_in(&f->list, i)) >= 0) {
            item->selected = 1;
            f->last = i;
            show_item(w, i);
        }
    }
}

/* The same in the window of this folder, if it has one. */
static void show_these(const char *folder, const struct list *these)
{
    EACH_WINDOW(w)
        if (same_path(folder_of(w)->path, folder))
            select_these(w, these);
}

/* The copies are there already, so this can't be stopped. */
static int look_on(const char *path, int part)
{
    (void)part;
    work_goes_on(path, 0);
    return 1;
}

/* A path for the copy: with its own name, unless that is taken there. */
static int path_for_copy(char to[PATH_SIZE], const char *folder,
                         const char *path, int is_folder)
{
    char around[PATH_SIZE];
    const char *name = last_name(path);
    folder_around(around, path);
    if (is_folder && is_into_itself(folder, path))
        return 0;
    return (!same_path(folder, around) &&
            new_path(to, folder, name, "", is_folder) &&
            strcmp(last_name(to), name) == 0 && !is_for_trash(to)) ||
           new_path(to, folder, name, " copy", is_folder);
}

/* A copy of all that is selected, into a folder, which can be its own. */
static void copy_to(const char *folder, struct window *w)
{
    static char path[PATH_SIZE], to[PATH_SIZE];
    static struct dir_entry copy;
    struct folder *f = w->data;
    struct list copies = { 0 };
    struct report r = { 0 };
    struct contents c;
    const struct item *item = f->list.items;
    int n = count_selected(f), parts = 0, ok = 1, first = first_selected(f);
    unsigned needs = 0;         /* so many KB of the disk, at least */
    const char *name = name_in(&f->list, first);
    int icon = n > 1 ? FOLDER : item[first].kind ? item[first].kind
                                                 : OTHER_FILE;
    begin_work(icon, saying("Looking into", n, name), 0);
    for (int i = first; i < f->list.count; i++) {
        if (!item[i].selected)
            continue;
        parts += part_of(item[i].size);
        needs += in_kib(item[i].size);
        if (item[i].is_folder && ok > 0 &&
            join(path, f->path, name_in(&f->list, i))) {
            ok = measure(path, &c, work_goes_on);
            parts += c.parts;
            needs += in_kib(c.bytes);
        }
    }
    look_at_disk();
    if (ok > 0 && disk.disk_free <= disk.disk_total &&
        needs > disk.disk_free) {       /* better now than after minutes */
        r.failed = n;
        snprintf(r.name, sizeof(r.name), "%s", name);
        snprintf(r.why, sizeof(r.why), "There isn't enough room on the disk.");
        ok = -1;
    }
    const char *text = saying("Copying", n, name);
    if (ok > 0)
        work_begins(icon, text, parts);
    new_step();
    for (int i = first; i < f->list.count && ok >= 0; i++) {
        if (!item[i].selected)
            continue;
        name = name_in(&f->list, i);
        int fits = join(path, f->path, name);
        if (!ok) {
            /* The one before may have been removed. And if the disk doesn't
             * work any more, each of the others takes long to fail. */
            work_says(text, 1);
            if (!work_goes_on(path, 0))
                break;
        }
        ok = fits && path_for_copy(to, folder, path, item[i].is_folder);
        if (ok)
            ok = copy_item(path, to, &item[i]);
        if (ok > 0) {
            snprintf(copy.name, sizeof(copy.name), "%s", name_of(to));
            copy.is_dir = item[i].is_folder;
            add_to(&copies, &copy);
            add_deed(COPIED, path, to, copy.is_dir);
        }
        if (ok >= 0)
            add_to_report(&r, path, ok);
    }
    if (r.done)
        look_at_copies(1, look_on);
    end_work();
    update();
    if (r.done)
        show_these(folder, &copies);
    free_list(&copies);
    show_report(&r, "copied");
}

void empty_trash(void)
{
    static struct dir_entry e;
    struct report r = { 0 };
    char text[100];
    unsigned pos = 0;
    int n = 0;
    while (list_dir(TRASH, &pos, &e) == 1)
        n += !is_dots(e.name);
    snprintf(text, sizeof(text), n == 1
             ? "The trash has %d item. Delete it for good?"
             : "The trash has %d items. Delete them for good?", n);
    if (!n || ask(CAUTION, text, "Delete|Cancel") != 0)
        return;
    begin_work(FULL_BIN, "Looking through the disk", 0);
    n = undo_half_moves(TRASH, &r, work_goes_on);
    if (n) {
        work_begins(FULL_BIN, "Emptying the trash", n * ONE);
        delete_inside(TRASH, &r, work_goes_on);
        forget_trash();
    }
    end_work();
    update();
    show_report(&r, "deleted");
}

/* ---- opening ------------------------------------------------------------ */

static void open_folder(const char *path, int view)
{
    EACH_WINDOW(w) {
        if (same_path(folder_of(w)->path, path)) {
            activate(w);
            return;
        }
    }
    struct folder *f = malloc(sizeof(*f));
    int got = f ? 1 : no_memory();
    if (f) {
        memset(f, 0, sizeof(*f));
        snprintf(f->path, sizeof(f->path), "%s", path);
        f->view = view;
        f->last = f->renaming = -1;
        busy();
        look_at_disk();
        f->seen = disk.disk_changes;
        got = read_folder(f);
    }
    if (got != 1) {
        char text[500];
        free(f);
        snprintf(text, sizeof(text), "“%s” can't be opened.\n%s",
                 name_of(path), why());
        ask(CAUTION, text, "OK");
        return;
    }
    struct window *new = open_window(&kind, name_of(path), WIDTH, HEIGHT, f);
    if (new) {
        set_total(new, height(new));
        EACH_WINDOW(w)
            redraw(w);          /* its icon is an open folder now */
    } else {
        free_list(&f->list);
        free(f);
    }
}

/* As somebody wanted it last. */
static int view_now(void)
{
    if (last_view < 0)
        last_view = kept_view();
    return last_view;
}

void open_directory(const char *path)
{
    open_folder(path, view_now());
}

/* The program's path as a command. What has a space in it needs quotes, and
 * at the end of a line so does an &. */
static void run(const char *path)
{
    char command[256];          /* the shell takes no longer ones */
    const char *quote = !strchr(path, ' ') && !strchr(path, '&') ? "" :
                        strchr(path, '\'') ? "\"" : "'";
    if (strlen(path) + 2 < sizeof(command)) {
        snprintf(command, sizeof(command), "%s%s%s", quote, path, quote);
        run_in_terminal(command);
    } else {
        ask(CAUTION, "This program can't be started. The names of the folders "
            "around it are too long together.", "OK");
    }
}

int open_thing(const char *path, int icon, int view, int *ran)
{
    if (icon == PDF_FILE || icon == OTHER_FILE)         /* why() not? */
        icon = kind_by_look(path);
    if (icon == FOLDER)
        open_folder(path, view == LAST_VIEW ? view_now() : view);
    else if (icon == TEXT_FILE || icon == BASIC_FILE)
        open_document(path);
    else if (icon == PICTURE_FILE)
        open_picture(path);
    else if (icon == WEB_FILE || icon == WEB_PICTURE)
        open_page(path);
    else if (icon == SHEET_FILE)
        open_sheet(path);
    else if (icon != PROGRAM)
        return 0;
    else if (!(*ran)++)
        run(path);
    return 1;
}

/* All that is selected, but only one program: there is one Terminal. And not
 * a whole crowd, for which nobody wants to close the windows again. */
static void open_selected(struct window *w)
{
    int view = folder_of(w)->view, ran = 0;
    int n = count_selected(folder_of(w));
    struct report r = { 0 };
    if (n > AT_ONCE) {
        char text[80];
        snprintf(text, sizeof(text), "%d items are selected. Up to %d can be "
                 "opened at once.", n, AT_ONCE);
        ask(NOTE, text, "OK");
        return;
    }
    char *all = selection(w);
    if (!all)
        return;
    busy();
    EACH_PATH(p, all)
        if (!open_thing(p + 1, *p, view, &ran))
            add_to_report(&r, p + 1, 0);
    free(all);
    show_report(&r, "shown");
}

static void get_info(struct window *w)
{
    static char path[PATH_SIZE], text[PATH_SIZE + 500];
    const struct folder *f = w->data;
    int i = first_selected(f);
    const struct item *item = &f->list.items[i];
    const char *name = name_in(&f->list, i);
    int icon = icon_of(w->data, i);
    struct contents c = { .bytes = item->size };
    struct date d;
    char size[24], more[40];
    if (item->is_folder && join(path, f->path, name)) {
        begin_work(FOLDER, saying("Looking into", 1, name), 0);
        measure(path, &c, work_goes_on);
        if (end_work())
            return;
    }
    size_text(size, in_kib(c.bytes));
    snprintf(more, sizeof(more), item->is_folder ? "in %u item%s"
                                                 : "(%u byte%s)",
             item->is_folder ? c.count : c.bytes,
             (item->is_folder ? c.count : c.bytes) == 1 ? "" : "s");
    split_date(&d, item->when);
    snprintf(text, sizeof(text), "%s\n\nKind: %s\nSize: %s %s\n"
             "Changed: %s %s %s%s %s\nWhere: %s%s", name,
             item->is_folder ? "folder" : icon == TEXT_FILE ? "text" :
             icon == BASIC_FILE ? "program in BASIC" :
             icon == PICTURE_FILE || icon == WEB_PICTURE ? "picture" :
             icon == WEB_FILE ? "page for Web" :
             icon == PDF_FILE ? "PDF" :
             icon == SHEET_FILE ? "sheet" :
             icon == PROGRAM ? "program" : "document", size, more,
             *d.day ? d.day : "nobody knows when", d.month, d.year,
             *d.day ? "," : "", d.time,
             f->path[1] ? "in " : "on the disk", f->path[1] ? f->path : "");
    ask(icon == OPEN_FOLDER ? FOLDER : large_icon_of(w->data, i), text, "OK");
}

const char *directory_in_front(void)
{
    EACH_WINDOW(w)
        if (!rest_of_path(folder_of(w)->path, TRASH))
            return folder_of(w)->path;
    return "/";
}

const char *window_folder(int i)
{
    EACH_WINDOW(w)
        if (i-- == 0)
            return folder_of(w)->path;
    return 0;
}

/* ---- a new name, typed in the place of the old one ---------------------- */

/* The field is as wide as its text, as long as there is room. */
static int room_for_field(const struct window *w)
{
    const struct folder *f = w->data;
    int end, size;
    list_columns(w, &end, &size);
    return in_rows(f) ? end - NAME_X - 4 : FIELD_W;
}

static void place_field(struct window *w)
{
    struct folder *f = w->data;
    struct rect icon, name, *r = &f->field.r;
    parts(w, f->renaming, &icon, &name);
    r->w = limit(text_width(SMALL, f->field.text) + 2, 30,
                 room_for_field(w));
    r->h = SMALL_HEIGHT;
    r->x = in_rows(f) ? NAME_X + 1
                      : limit(icon.x + 16 - r->w / 2, 4, w->w - 4 - r->w);
    r->y = name.y + in_rows(f);
    redraw(w);
}

static void start_rename(struct window *w, int i)
{
    struct folder *f = w->data;
    const char *name = name_in(&f->list, i);
    struct rect r = { 0, 0, room_for_field(w), SMALL_HEIGHT };
    select_only(w, i);
    show_item(w, i);
    f->renaming = i;
    f->is_new = 0;
    f->rename_at = 0;
    f->tried = 0;
    field_init(&f->field, SMALL, &r, name, NAME_SIZE);
    /* What kind of file it is should stay, unless somebody means it. */
    if (!f->list.items[i].is_folder)
        f->field.to -= (int)strlen(ending_of(name));
    caret_now();
    place_field(w);
}

static void stop_rename(struct window *w)
{
    folder_of(w)->renaming = -1;
    redraw(w);
}

/* The first part of finish_rename. */
static int use_new_name(struct window *w, int quiet)
{
    static char path[PATH_SIZE], to[PATH_SIZE], text[NAME_SIZE + 300];
    static char name[NAME_SIZE];
    struct folder *f = w->data;
    const char *old = name_in(&f->list, f->renaming), *new;
    int given = 0;
    /* The field keeps the spaces around it, as the user may go on there, and
     * so does an old name that has some. */
    snprintf(name, sizeof(name), "%s", f->field.text);
    new = trim(name);
    if (!*new || strcmp(new, old) == 0 || strcmp(f->field.text, old) == 0) {
        stop_rename(w);
        return 1;
    }

    if (is_name(new) && join(path, f->path, old) && join(to, f->path, new)) {
        if (quiet && warning(path))
            return 0;
        if (!is_sure(path)) {
            stop_rename(w);
            return 1;
        }
        given = give_name(path, to);
        if (given > 0) {
            int is_folder = f->list.items[f->renaming].is_folder;
            new_step();
            add_deed(f->is_new ? MADE : MOVED, path, to, is_folder);
            moved(path, to);
            stop_rename(w);
            update();
            int i = find_in(&f->list, is_folder, new);
            if (i >= 0) {
                select_only(w, i);
                show_item(w, i);
            }
            return 1;
        }
        snprintf(text, sizeof(text), "“%s” can't be renamed.\n%s", old,
                 why());
    } else {
        snprintf(text, sizeof(text), "%s", why());
    }
    if (!quiet)
        ask(CAUTION, text, "OK");
    if (!quiet && given < 0)
        stop_rename(w);
    return 0;
}

/*
 * Give the item its new name, if it is one. 0 if that isn't possible: then
 * the field stays, with what was typed, unless no other name would do. In
 * tick there can't be a dialog, so it has to be quiet.
 */
static int finish_rename(struct window *w, int quiet)
{
    hands_off++;
    int ok = use_new_name(w, quiet);
    hands_off--;
    return ok;
}

/* Clicking on another window, or doing something there, means that the name is
 * right. It gets it before anything else is done: Undo is about the last. */
static void finish_others(void)
{
    EACH_WINDOW(w) {
        struct folder *f = w->data;
        if (f->renaming >= 0 && w != active && !f->tried)
            f->tried = !finish_rename(w, 1);
    }
}

void new_folder(void)
{
    static char path[PATH_SIZE];
    open_folder(directory_in_front(), view_now());
    struct window *w = active;
    if (w->kind != &kind)
        return;                 /* there wasn't enough memory */
    struct folder *f = w->data;
    if (f->renaming >= 0 && !finish_rename(w, 0))
        return;
    finish_others();
    if (!new_path(path, f->path, "New Folder", "", 1) ||
        !make_folder(path)) {
        char text[200];
        snprintf(text, sizeof(text), "There can't be a new folder here.\n%s",
                 why());
        ask(CAUTION, text, "OK");
        return;
    }
    new_step();
    add_deed(MADE, path, path, 1);
    update();
    int i = find_in(&f->list, 1, name_of(path));
    if (i >= 0) {
        start_rename(w, i);
        f->is_new = 1;
    }
}

/* ---- undo --------------------------------------------------------------- */

static int count_deeds(int done)
{
    int n = 0;
    EACH_DEED(d, done)
        n++;
    return n;
}

int can_undo_files(int redo)
{
    return redo ? count_deeds(0) > 0 : deeds != 0;
}

/* What couldn't be turned round stays as it is, and the same can be tried once
 * more. Only when all is taken back, Undo does it again. */
void undo_files(int redo)
{
    static char from[PATH_SIZE], folder[PATH_SIZE];
    static struct dir_entry e;
    struct list turned = { 0 };
    struct report r = { 0 };
    const char *name = 0, *how = "moved";
    int trash = 0;
    finish_others();
    int done = !redo && count_deeds(1) > 0, n = count_deeds(done);
    EACH_DEED(d, done) {
        const char *now = d->path[done], *there = d->path[!done];
        if (!is_sure(now))
            return;
        if (name)
            continue;
        /* All of them go from one folder to another one. */
        name = name_of(d->what == MADE ? d->path[1] : now);
        folder_around(folder, *there || d->what == MADE ? there : TRASH "/");
        folder_around(from, now);
        trash = same_path(folder, TRASH);
        if (d->what == MADE)
            how = done ? "removed" : "made";
        else if (d->what == MOVED && same_path(folder, from))
            how = "renamed";
        else if (trash)
            how = "moved to the trash";
        else if (d->what == COPIED || done)
            how = "put back";
    }
    if (!name || (trash && !trash_is_there(0, n)))
        return;
    int icon = trash ? FULL_BIN : FOLDER;
    begin_work(icon, saying("Looking into", n, name), 0);
    int go = !done || look_at_copies(0, work_goes_on);
    if (go)
        work_begins(icon, saying("Moving", n, name), n);
    EACH_DEED(d, done) {
        snprintf(from, sizeof(from), "%s", d->path[done]);
        if (!go || !work_goes_on(from, 1))
            break;
        int ok = turn_round(d);
        add_to_report(&r, *from ? from : d->path[1], ok);
        if (!ok)
            continue;
        const char *to = d->path[!done];
        if (*from && *to)
            moved(from, to);
        else if (*from)
            path_changed(from, 0);
        if (*to) {
            snprintf(e.name, sizeof(e.name), "%s", name_of(to));
            e.is_dir = d->start != 0;
            add_to(&turned, &e);
        }
    }
    end_work();
    update();
    if (r.done)
        show_these(folder, &turned);
    free_list(&turned);
    show_report(&r, how);
}

/* ---- dragging ----------------------------------------------------------- */

/* A frame over the white: what it touches is selected, or with Shift the
 * other way round than before. In a list, all of a row counts. */
static void drag_frame(struct window *w, int x, int y, int mods)
{
    struct folder *f = w->data;
    int to_x = x, to_y = y, held = 1;
    if (!(mods & MOD_SHIFT))
        select_all(w, 0);
    for (int i = 0; i < f->list.count; i++)
        f->list.items[i].before = f->list.items[i].selected;
    for (;;) {
        scroll_into_view(w, to_y, 1);
        to_x = limit(to_x, 0, w->w - 1);
        to_y = limit(to_y, w->scroll, w->scroll + w->h - 1);
        struct rect r = { x < to_x ? x : to_x, y < to_y ? y : to_y, 0, 0 };
        r.w = x + to_x - 2 * r.x + 1;
        r.h = y + to_y - 2 * r.y + 1;
        for (int i = 0; i < f->list.count; i++) {
            struct item *item = &f->list.items[i];
            struct rect icon, name, row = cell(w, i);
            parts(w, i, &icon, &name);
            int touched = in_rows(f) ? overlap(&row, &r)
                                     : overlap(&icon, &r) || overlap(&name, &r);
            if (item->selected != (item->before ^ touched))
                redraw(w);
            item->selected = (unsigned char)(item->before ^ touched);
            if (touched)
                f->last = i;
        }
        r.x += w->x;
        r.y += w->y - w->scroll;
        struct rect in = { w->x, w->y, w->w, w->h };
        r = common(&r, &in);
        show_outlines(&r, 1);
        if (!held)              /* where it was let go counts as well */
            break;
        held = mouse_held(w, &to_x, &to_y);
    }
    show_outlines(0, 0);
}

/* With Ctrl or Alt, what is dragged stays, and a copy goes there. But nobody
 * needs a copy in the trash, where Undo would put it. */
static int is_copied(const char *target)
{
    return mouse_mods & (MOD_CTRL | MOD_ALT) && !rest_of_path(target, TRASH);
}

/*
 * Where would things from this window go if they were let go there? Null
 * for nowhere, also if they are there already. The disk's icon, the bin's or
 * a folder's is inverted then, or the first line of a window.
 */
static const char *find_target(const struct window *from, int x, int y)
{
    static char path[PATH_SIZE];
    const struct folder *source = from->data;
    const char *found = path_on_ground(x, y);
    struct window *w = window_at(x, y);
    int item = -1;
    if (w && w->kind == &kind) {
        const struct folder *f = w->data;
        struct rect in = { w->x, w->y, w->w, w->h };
        if (inside(&in, x, y))
            item = item_at(w, x - w->x, y - w->y + w->scroll, 1);
        if (item >= 0 && (!f->list.items[item].is_folder ||
                          (w == from && f->list.items[item].selected)))
            item = -1;
        found = f->path;
        if (item >= 0)
            found = join(path, f->path, name_in(&f->list, item)) ? path : 0;
    }
    if (found && same_path(found, source->path) && !is_copied(found))
        found = 0;
    if (!found || w->kind != &kind)
        w = 0;

    light_on_ground(found && !w ? found : 0);
    if (w != over.w || item != over.item) {
        if (over.w)
            redraw(over.w);
        if (w)
            redraw(w);
        over.w = w;
        over.item = item;
    }
    return found;
}

/* The outlines of what is selected follow the mouse. */
static void drag_items(struct window *w, int x, int y)
{
    const struct folder *f = w->data;
    struct rect start[32], now[32], icon, name;
    const char *target = 0;
    int n = 0, to_x, to_y;
    /* Only of what can be seen, and first all icons, if they are many. */
    for (int names = 0; names < 2; names++) {
        for (int i = 0; i < f->list.count && n < 32; i++) {
            struct rect r = cell(w, i);
            if (!f->list.items[i].selected || r.y + r.h <= w->scroll ||
                r.y >= w->scroll + w->h || (names && in_rows(f)))
                continue;
            parts(w, i, &icon, &name);
            if (in_rows(f))
                icon.w = name.x + name.w - icon.x;
            start[n++] = names ? name : icon;
        }
    }
    over.from = w;
    EACH_WINDOW(other)
        redraw(other);
    while (mouse_held(w, &to_x, &to_y)) {
        target = find_target(w, to_x + w->x, to_y + w->y - w->scroll);
        for (int i = 0; i < n; i++) {
            now[i] = start[i];
            now[i].x += w->x + to_x - x;
            now[i].y += w->y - w->scroll + to_y - y;
        }
        show_outlines(now, n);
    }
    target = find_target(w, to_x + w->x, to_y + w->y - w->scroll);
    show_outlines(0, 0);
    light_on_ground(0);
    over.from = over.w = 0;
    EACH_WINDOW(other)
        redraw(other);
    if (target && is_copied(target))
        copy_to(target, w);
    else if (target)
        move_to(target, w);
}

/* The button is down on an item. 1 if it was let go there again, and nothing
 * has been dragged. */
static int press_item(struct window *w, int i, int x, int y, int mods)
{
    struct folder *f = w->data;
    struct item *item = &f->list.items[i];
    int alone = item->selected && count_selected(f) == 1;
    int to_x, to_y, held;
    struct rect icon, name;
    if (mods & MOD_SHIFT) {
        item->selected = !item->selected;
        redraw(w);
    } else if (!item->selected) {
        select_only(w, i);
    }
    f->last = i;
    do {
        held = mouse_held(w, &to_x, &to_y);
        int dx = to_x - x, dy = to_y - y;
        if (item->selected && dx * dx + dy * dy > 9) {
            drag_items(w, x, y);
            return 0;
        }
    } while (held);
    if (mods & MOD_SHIFT)
        return 1;
    select_only(w, i);
    parts(w, i, &icon, &name);
    if (alone && inside(&name, x, y))
        f->rename_at = (ticks() + 50) | 1;
    return 1;
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct folder *f = w->data;
    if (f->renaming >= 0) {
        if (inside(&f->field.r, x, y)) {
            field_click(w, &f->field, x, clicks, mods);
            return;
        }
        /* With a new name, there may be something else under the mouse now,
         * so this click does no more. */
        unsigned seen = f->seen;
        if (!finish_rename(w, 0) || f->seen != seen)
            return;
    }
    finish_others();
    f->rename_at = 0;
    f->typed[0] = '\0';
    int twice = clicks == 2 && !(mods & MOD_SHIFT);
    int i = item_at(w, x, y, twice);
    hands_off++;
    if (i < 0)
        drag_frame(w, x, y, mods);
    /* Clicking on something and then dragging it at once isn't a double
     * click: that is over when the button is let go. */
    int opens = i >= 0 && press_item(w, i, x, y, mods) && twice;
    hands_off--;
    if (opens) {
        f->rename_at = 0;
        open_selected(w);
    }
}

/* ---- keys, commands and time -------------------------------------------- */

/* The next item for an arrow: in the last row it may be further to the left
 * than in the one before. */
static int neighbour(const struct window *w, int key)
{
    const struct folder *f = w->data;
    int last = f->list.count - 1, across = columns(w), i = f->last;
    if (i < 0 || !f->list.items[i].selected)
        return 0;
    if (key == KEY_LEFT || key == KEY_RIGHT)
        return in_rows(f) ? i : limit(key == KEY_LEFT ? i - 1 : i + 1, 0,
                                      last);
    if (key == KEY_UP)
        return i < across ? i : i - across;
    return i / across < last / across ? limit(i + across, 0, last) : i;
}

/* The first name that begins with what has been typed, or -1. Letters belong
 * together if there is less than a second and nothing else between them. */
static int typed_name(struct folder *f, int letter, unsigned when)
{
    size_t n = when - f->typed_at < SECOND ? strlen(f->typed) : 0;
    if (n + 4 < sizeof(f->typed))
        n += (size_t)utf8_put((uint32_t)letter, f->typed + n);
    f->typed[n] = '\0';
    f->typed_at = when;
    for (int i = 0; i < f->list.count; i++)
        if (begins_with(name_in(&f->list, i), f->typed))
            return i;
    return -1;
}

static void key(struct window *w, int key, const struct event *e)
{
    struct folder *f = w->data;
    int page = w->h - w->kind->line, i = -1;
    if (f->renaming >= 0) {
        if (key == '\n') {
            finish_rename(w, 0);
        } else if (key == 27) {
            stop_rename(w);
        } else {
            f->field.r.w = room_for_field(w);
            field_key(&f->field, key, e);
            place_field(w);
        }
        return;
    }
    f->rename_at = 0;
    if (!f->list.count)
        return;
    if (key >= ' ' && key < KEY_UP)
        i = typed_name(f, key, e->when);
    else
        f->typed[0] = '\0';
    switch (key) {
    case '\n':
        if (possible(DO_OPEN))
            do_command(DO_OPEN);
        break;
    case KEY_DELETE:            /* Backspace is for a letter typed wrong */
        if (possible(DO_TRASH))
            do_command(DO_TRASH);
        break;
    case KEY_UP:
    case KEY_DOWN:
    case KEY_LEFT:
    case KEY_RIGHT:
        i = neighbour(w, key);
        break;
    case KEY_PAGE_UP:
        scroll_to(w, w->scroll - page);
        break;
    case KEY_PAGE_DOWN:
        scroll_to(w, w->scroll + page);
        break;
    case KEY_HOME:
        scroll_to(w, 0);
        break;
    case KEY_END:
        scroll_to(w, w->total);
        break;
    }
    if (i >= 0) {
        select_only(w, i);
        show_item(w, i);
    }
}

/* The icon tells what can be run. */
static int is_to_run(struct folder *f)
{
    int icon = icon_of(f, first_selected(f));
    return icon == BASIC_FILE || icon == PROGRAM;
}

/* A program in BASIC gets the window of its text as well: a mistake in it is
 * shown there. */
static void run_selected(struct window *w)
{
    static char path[PATH_SIZE];
    struct folder *f = w->data;
    int i = first_selected(f);
    if (icon_of(f, i) != BASIC_FILE)
        open_selected(w);
    else if (join(path, f->path, name_in(&f->list, i)))
        run_document(path);
}

static int can(struct window *w, int command)
{
    struct folder *f = w->data;
    int n = count_selected(f);
    if (f->renaming >= 0 && field_can(&f->field, command))
        return 1;
    switch (command) {
    case DO_UNDO:
    case DO_REDO:
        return can_undo_files(command == DO_REDO);
    case DO_OPEN:
        return n > 0;
    case DO_GET_INFO:
    case DO_RENAME:
        return n == 1;
    case DO_RUN:
        return n == 1 && is_to_run(f);
    case DO_DUPLICATE:          /* see is_copied */
    case DO_TRASH:
        return n > 0 && !rest_of_path(f->path, TRASH);
    case DO_SELECT_ALL:
        return f->list.count > 0;
    case DO_ICONS:
    case DO_LIST:
    case DO_BY_DATE:
        return command - DO_ICONS == (int)f->view ? CHECKED : 1;
    }
    return 0;
}

static void change_view(struct window *w, int view)
{
    struct folder *f = w->data;
    f->view = last_view = view;
    f->last = sort(&f->list, view == BY_DATE, f->last);
    set_total(w, height(w));
    scroll_to(w, 0);
    if (f->last >= 0)
        show_item(w, f->last);
    redraw(w);
    keep_view(view);
}

static void command(struct window *w, int command)
{
    struct folder *f = w->data;
    if (f->renaming >= 0) {
        if (field_can(&f->field, command)) {
            f->field.r.w = room_for_field(w);
            hands_off++;        /* it may have to say that it can't */
            field_command(&f->field, command);
            hands_off--;
            place_field(w);
            return;
        }
        if (!finish_rename(w, 0))
            return;
    }
    finish_others();
    if (!can(w, command))       /* what was selected may be gone now */
        return;
    f->rename_at = 0;
    f->typed[0] = '\0';
    switch (command) {
    case DO_OPEN:
        open_selected(w);
        break;
    case DO_RUN:
        run_selected(w);
        break;
    case DO_UNDO:
    case DO_REDO:
        undo_files(command == DO_REDO);
        break;
    case DO_DUPLICATE:
        copy_to(f->path, w);
        break;
    case DO_GET_INFO:
        get_info(w);
        break;
    case DO_RENAME:
        start_rename(w, first_selected(f));
        break;
    case DO_TRASH:
        move_to(TRASH, w);
        break;
    case DO_SELECT_ALL:
        select_all(w, 1);
        break;
    case DO_ICONS:
    case DO_LIST:
    case DO_BY_DATE:
        change_view(w, command - DO_ICONS);
        break;
    }
}

static void tick(struct window *w)
{
    static unsigned last, rest; /* so long nothing is read again after that */
    struct folder *f = w->data;
    const struct rect *r = &f->field.r;
    unsigned now = ticks();
    if (hands_off)
        return;
    if (f->renaming >= 0) {
        if (w == active)
            f->tried = 0;
        finish_others();
        redraw_part(w, r->x, r->y, r->w, r->h);
        return;
    }
    if (f->rename_at && (int)(now - f->rename_at) >= 0) {
        f->rename_at = 0;
        if (w == active && !menu_is_open && count_selected(f) == 1 &&
            f->last >= 0) {
            start_rename(w, f->last);
            return;
        }
    }
    if ((f->no_room || f->seen != machine.disk_changes) &&
        now - last >= rest) {
        if (read_again(w) < 0)
            close_window(w);
        /* If the disk is slow and somebody changes it all the time, others
         * need the time as well. */
        last = ticks();
        rest = 4 * (last - now);
    }
}

static void resized(struct window *w)
{
    if (folder_of(w)->renaming >= 0)
        place_field(w);
    set_total(w, height(w));
}

static void let_go(struct window *w)
{
    struct folder *f = w->data;
    if (f->renaming >= 0)       /* the old name is good enough for closing */
        finish_rename(w, 0);
    free_list(&f->list);
    free(f);
    EACH_WINDOW(other)
        redraw(other);          /* its icon is a closed folder again */
}

static int find(struct window *w, const char *word)
{
    search_folder(folder_of(w)->path, word);
    return FOUND;               /* or nobody knows yet */
}

static int pointer(struct window *w, int x, int y)
{
    const struct folder *f = w->data;
    return f->renaming >= 0 && inside(&f->field.r, x, y) ? BEAM : ARROW;
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 200, .min_h = 64, .line = 26,
    .header = HEADER, .draw = draw, .draw_header = draw_header,
    .click = click, .key = key, .tick = tick, .resized = resized,
    .close = let_go, .can = can, .command = command, .pointer = pointer,
    .find = find,
};
