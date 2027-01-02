#include "desktop.h"
#include "disk.h"

/* A list of folders to save something in: those on the way to the one that is
 * chosen now, those inside of it, and those that have a window. */

static struct spot {
    char *path;                 /* "" for a name of what follows */
    const char *name;           /* as it is shown */
    int indent;                 /* so many dots further to the right */
} *spots;
static int count, room;

/* If there isn't enough memory, the list is shorter. */
static int add(const char *path, int depth)
{
    size_t size = strlen(path) + 1;
    if (count == room) {
        void *more = realloc(spots, (size_t)(room + 32) * sizeof(*spots));
        if (!more)
            return 0;
        spots = more;
        room += 32;
    }
    struct spot *s = &spots[count];
    s->path = malloc(size);
    if (!s->path)
        return 0;
    memcpy(s->path, path, size);
    s->name = name_of(s->path);
    s->indent = min(depth, 9) * 12;
    count++;
    return 1;
}

static int is_there(const char *path)
{
    for (int i = 0; i < count; i++)
        if (same_path(spots[i].path, path))
            return 1;
    return 0;
}

/* Programs and what is thrown away are no company for a letter. */
static int is_fit(const char *path)
{
    return !rest_of_path(path, "/bin") && !rest_of_path(path, TRASH);
}

/* The folders in this one, by their names. */
static void add_inside(const char *folder, int depth)
{
    static struct dir_entry e;
    static char path[PATH_SIZE];
    unsigned pos = 0;
    int from = count;
    while (list_dir(folder, &pos, &e) == 1) {
        if (!e.is_dir || is_dots(e.name) || !join(path, folder, e.name) ||
            !is_fit(path) || !add(path, depth))
            continue;
        struct spot new = spots[count - 1];
        int i = count - 1;
        for (; i > from && compare(spots[i - 1].name, new.name) > 0; i--)
            spots[i] = spots[i - 1];
        spots[i] = new;
    }
    forget();
}

/* Two of them can have the same name, so here it is all of the path. */
static void add_windows(void)
{
    const char *path;
    int title = 0;
    for (int i = 0; window_folder && (path = window_folder(i)); i++) {
        if (!is_fit(path) || is_there(path))
            continue;
        if (!title && !(title = add("", 0)))
            return;
        if (add(path, 1))
            spots[count - 1].name = spots[count - 1].path + 1;
    }
}

static void get(void *data, int i, struct choice *c)
{
    const int *now = data;
    c->is_title = !*spots[i].path;
    c->name = c->is_title ? "Open windows" : spots[i].name;
    c->indent = spots[i].indent;
    c->on = i == *now;
}

static void choose(void *data, int i)
{
    int *now = data;
    *now = i;
}

void choose_folder(char *folder, const struct rect *r)
{
    char path[PATH_SIZE];
    int depth = 0, now, before;
    /* All that are around it have a slash behind their names. */
    add("/", depth++);
    for (const char *s = folder + 1; *s; s++) {
        if (*s != '/')
            continue;
        snprintf(path, (size_t)(s - folder) + 1, "%s", folder);
        add(path, depth++);
    }
    if (folder[1])
        add(folder, depth++);
    now = before = count - 1;
    add_inside(folder, depth);
    add_windows();
    struct choices c = { .count = count, .now = now, .get = get,
                         .choose = choose, .data = &now };
    choose_from(&c, r);
    if (now != before)
        snprintf(folder, PATH_SIZE, "%s", spots[now].path);
    while (count)
        free(spots[--count].path);
    free(spots);
    spots = 0;
    room = 0;
}
