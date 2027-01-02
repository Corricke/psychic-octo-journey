#include "desktop.h"
#include "undo.h"

struct deed *deeds;
static struct deed **end;       /* where the next one of this step goes */
static int begins, too_much;

void forget_deeds(void)
{
    while (deeds) {
        struct deed *d = deeds;
        deeds = d->next;
        free(d);
    }
}

void forget_trash(void)
{
    for (struct deed **place = &deeds, *d; (d = *place); ) {
        if (rest_of_path(d->path[d->done], TRASH)) {
            *place = d->next;
            free(d);
        } else {
            place = &d->next;
        }
    }
}

void new_step(void)
{
    begins = 1;
}

/* Where a folder begins on the disk: that is the same for as long as it is
 * there, wherever it goes. 0 if it is none. */
static unsigned start_of(const char *path)
{
    struct dir_entry e;         /* the first one is the folder itself */
    unsigned pos = 0, start;
    forget();
    start = list_dir(path, &pos, &e) == 1 ? e.start : 0;
    forget();
    return start;
}

struct deed *add_deed(int what, const char *from, const char *to)
{
    size_t room = (size_t)max((int)strlen(from), (int)strlen(to)) +
                  sizeof(TRASH " 999");
    struct deed *d;
    if (begins) {
        forget_deeds();
        end = &deeds;
        begins = too_much = 0;
    }
    if (too_much)
        return 0;
    d = malloc(sizeof(*d) + 2 * room);
    if (!d) {
        too_much = 1;
        forget_deeds();
        return 0;
    }
    memset(d, 0, sizeof(*d));
    d->was.start = what == MADE ? start_of(to) : 0;
    /* Before a new folder got its name, somebody else can have put a file in
     * its place. Then that has only got another name. */
    d->what = what == MADE && !d->was.start ? MOVED : what;
    d->done = 1;
    d->room = room;
    d->path[0] = (char *)(d + 1);
    d->path[1] = d->path[0] + room;
    snprintf(d->path[0], room, "%s", d->what == MOVED ? from : "");
    snprintf(d->path[1], room, "%s", to);
    *end = d;
    end = &d->next;
    return d;
}

int look_at_deeds(int is_done, int made, may_go_on *go_on)
{
    static struct dir_entry e;
    static char folder[PATH_SIZE];
    struct contents c;
    unsigned pos = 0;
    *folder = '\0';
    EACH_DEED(d, is_done) {
        memset(&d->is, 0, sizeof(d->is));
        folder_around(folder, d->path[is_done]);
    }
    /* All are in the same one, and looking for each would take long. */
    while (*folder && list_dir(folder, &pos, &e) == 1)
        EACH_DEED(d, is_done)
            if (compare(last_name(d->path[is_done]), e.name) == 0)
                d->is = (struct look){ 1, e.is_dir ? e.start : 0,
                                       entry_mark(0, "", &e) };
    forget();
    EACH_DEED(d, is_done) {
        if (d->what == COPIED && d->done && d->is.start) {
            if (measure(d->path[1], &c, go_on) < 0)
                return 0;
            d->is.mark = c.mark;
        }
        if (made)
            d->was = d->is;
    }
    return 1;
}

/* To its other place, where nothing may be. `to` says where it is then. */
static int move_over(struct deed *d, char to[PATH_SIZE])
{
    char folder[PATH_SIZE], now[PATH_SIZE];
    const char *from = d->path[d->done], *there = d->path[!d->done];
    folder_around(now, from);
    folder_around(folder, *there ? there : TRASH "/");
    /* What is thrown away gets a number if it needs one. And without a new
     * name, one stays that nobody could type, or that can't be shown. */
    if (!*there || (same_path(folder, TRASH) && !same_path(now, TRASH)) ||
        d->is_short || strcmp(last_name(from), last_name(there)) == 0) {
        int ok = move_into(folder, from, d->was.start != 0, to);
        d->is_short |= ok == 2;
        return ok;
    }
    snprintf(to, PATH_SIZE, "%s", there);
    return give_name(from, there) > 0;
}

int turn_round(struct deed *d)
{
    const char *from = d->path[d->done];
    char to[PATH_SIZE];
    int ok;
    to[0] = '\0';
    if (d->what == MADE && !d->done) {
        snprintf(to, sizeof(to), "%s", d->path[1]);
        ok = make_folder(to);
        d->was.start = ok ? start_of(to) : 0;
    } else if (!d->is.is_there || d->is.start != d->was.start ||
               (d->what == MADE && !(d->was.start &&
                                     start_of(from) == d->was.start))) {
        ok = because(gone);     /* something else may have its name */
    } else if (d->what == MADE) {
        ok = remove_empty(from);
    } else if (d->what == COPIED && d->done && d->is.mark != d->was.mark) {
        ok = because("It has been changed since then.");
    } else {
        ok = move_over(d, to);
    }
    if (!ok)
        return 0;
    d->done = !d->done;
    if (*to)
        snprintf(d->path[d->done], d->room, "%s", to);
    return 1;
}
