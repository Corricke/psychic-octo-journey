#include "paper.h"
#include "program.h"

/* Texts and pictures as files. */

static struct paper *papers;            /* all that have a window */

/* ---- the file ----------------------------------------------------------- */

/* Has it a file to be saved in? One that was thrown away doesn't count: with
 * the trash the new contents would be gone as well. */
static int has_file(const struct paper *p)
{
    return *p->path && !rest_of_path(p->path, TRASH);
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
            if (look_up(path, &e) && n + 1 + strlen(e.name) < PATH_SIZE)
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

/* Has another program changed the file? Or is it only one with a similar name
 * that look_up has found, since it is gone? */
static int is_other_file(const struct paper *p, const struct dir_entry *now)
{
    return !same_path(now->name, p->name) || !is_unchanged(now, &p->entry);
}

/* If somebody else has deleted the file, the contents are only here. */
static void look_for_file(struct paper *p)
{
    struct dir_entry e;
    if (*p->path &&
        (!look_up(p->path, &e) || !same_path(e.name, p->name))) {
        p->kind->set_saved(p->w, 0);
        paper_title(p);
    }
}

void paper_tick(struct paper *p)
{
    if (p->seen != machine.disk_changes)
        look_for_file(p);
    p->seen = machine.disk_changes;
}

/* ---- the title and the questions ---------------------------------------- */

void paper_title(struct paper *p)
{
    char title[sizeof(p->w->title)];
    snprintf(title, sizeof(title), "%s%s",
             p->kind->is_changed(p->w) ? "• " : "", p->name);
    if (strcmp(title, p->w->title) != 0)
        set_title(p->w, title);
}

/* A question or a message with a name in it. */
static int ask_about(const char *before, const char *name, const char *after,
                     const char *buttons)
{
    char text[400];
    snprintf(text, sizeof(text), "%s“%s”%s", before, name, after);
    return ask(CAUTION, text, buttons);
}

void complain_about(const char *name, const char *what)
{
    char text[500];
    snprintf(text, sizeof(text), "“%s” %s", name, what);
    complain(text);
}

/* ---- saving ------------------------------------------------------------- */

static void set_name(struct paper *p, const char *path)
{
    snprintf(p->name, sizeof(p->name), "%s", name_of(path));
    if (p->kind->renamed)
        p->kind->renamed(p->w);
}

/* Returns 1 if all of it is safely on the disk. If not, a file that was there
 * is as it was, and it is -1 if another name is wanted: see paper_kind. */
static int write_file(struct paper *p, const char *path)
{
    int ready = p->kind->prepare ? p->kind->prepare(p->w, path) : 1;
    if (ready <= 0)
        return ready;
    busy();
    forget();
    int fd = open(path, O_WRONLY), written = 0;
    if (fd >= 0) {
        written = p->kind->write(p->w, fd);
        if (close(fd) < 0)
            fd = -1;
    }
    if (fd < 0 || !written) {
        complain_about(name_of(path), "couldn't be saved.");
        return 0;
    }
    /* Another window may have the file that was there before. */
    for (struct paper *other = papers; other; other = other->next)
        if (same_path(other->path, path))
            other->entry.size = 0xFFFFFFFF;
    if (path != p->path)
        snprintf(p->path, sizeof(p->path), "%s", path);
    look_up(path, &p->entry);
    set_name(p, path);
    p->kind->set_saved(p->w, 1);
    paper_title(p);
    return 1;
}

/* May a file be written there, under a new name? If not, it has been said
 * why. */
static int is_free(const char *path)
{
    const char *name = name_of(path);
    char folder[PATH_SIZE];
    struct dir_entry e;
    int fd;
    if (!is_name(name) || is_for_trash(path)) {
        ask(CAUTION, why(), "OK");
        return 0;
    }
    if (!path[1] || (look_up(path, &e) && e.is_dir)) {
        ask_about("There is a folder ", name, " already.", "OK");
        return 0;
    }
    folder_around(folder, path);
    if (folder_exists(folder) == 0) {
        ask_about("There is no folder ", name_of(folder), ".", "OK");
        return 0;
    }
    forget();
    fd = open(path, O_TRY);
    if (fd == E_MISSING)
        return 1;
    if (fd < 0) {
        complain_about(name, "can't be saved there.");
        return 0;
    }
    close(fd);
    return ask_about("There is a file ", name, " already. Replace it?",
                     "Cancel|Replace") == 1;
}

/* The path for a name that was typed. 0 if it is too long. */
static int new_place(char path[PATH_SIZE], const char *folder,
                     const char *typed, const char *ending, int always)
{
    char whole[PATH_SIZE + 20];
    struct dir_entry e;
    if (!make_path(path, folder, typed))
        return 0;
    const char *now = ending_of(path);
    if (!path[1] || (always ? compare(now, ending) == 0
                            : *now || look_up(path, &e)))
        return 1;               /* what is there is meant as it is */
    snprintf(whole, sizeof(whole), "%s%s", path, ending);
    return make_path(path, "/", whole);
}

int ask_for_path(const char *text, const char *folder, char name[256],
                 const char *ending, int always, char path[PATH_SIZE])
{
    for (;;) {
        if (ask_text(NOTE, text, name, 256, "Save|Cancel") != 0)
            return 0;
        const char *typed = trim(name);
        if (!new_place(path, folder, typed, ending, always))
            ask(CAUTION, "This name is too long.", "OK");
        else if (*typed && is_free(path))
            return 1;
    }
}

void folder_beside(char folder[PATH_SIZE], const char *path)
{
    folder_around(folder, path);
    if (*path && !rest_of_path(path, TRASH) && folder_exists(folder) != 0)
        return;
    snprintf(folder, PATH_SIZE, "%s",
             directory_in_front ? directory_in_front() : "/");
    /* The window of a program that was started is no place for a letter. */
    if (rest_of_path(folder, "/bin"))
        folder[1] = '\0';
}

/* This name, but with the ending that is usual for such a file. */
static void usual_name(const struct paper *p, char name[256],
                       const char *like)
{
    int n = (int)(strlen(like) - strlen(ending_of(like)));
    snprintf(name, 256, "%s", like);
    snprintf(name + n, (size_t)(256 - n), "%s", p->ending);
}

/* With `usual`, its name gets the usual ending, whatever it has now. */
static int save_as(struct paper *p, int usual)
{
    char folder[PATH_SIZE], path[PATH_SIZE], name[256], text[700];
    /* A name without an ending gets the one that the file has now, or what
     * something new should have. */
    const char *now = ending_of(p->name);
    const char *ending = !usual && (*p->path || *now) ? now : p->ending;
    folder_beside(folder, p->path);
    if (usual)
        usual_name(p, name, p->name);
    else
        snprintf(name, sizeof(name), "%s%s", p->name, *now ? "" : ending);
    const char *where = name_of(folder);
    if (*p->path && !has_file(p))
        snprintf(text, sizeof(text), "“%s” is in the trash. Save this %s "
                 "in “%s” as:", p->name, p->what, where);
    else
        snprintf(text, sizeof(text), "Save this %s in “%s” as:", p->what,
                 where);
    while (ask_for_path(text, folder, name, ending, 0, path)) {
        int done = write_file(p, path);
        if (done > 0)
            return 1;
        if (done < 0) {
            ending = p->ending;
            usual_name(p, name, name_of(path));
        }
    }
    return 0;
}

int paper_save_as(struct paper *p)
{
    return save_as(p, 0);
}

int paper_save(struct paper *p)
{
    struct dir_entry now;
    if (!has_file(p))
        return paper_save_as(p);
    if (look_up(p->path, &now) && is_other_file(p, &now) &&
        ask_about("", p->name, " has changed on the disk since you opened "
                  "it. Replace it?", "Cancel|Replace") != 1)
        return 0;
    int done = write_file(p, p->path);
    return done < 0 ? save_as(p, 1) : done;
}

int paper_can_save(const struct paper *p)
{
    return !*p->path || p->kind->is_changed(p->w);
}

void paper_prints(const struct paper *p, const char *what,
                  struct printing *to)
{
    static char name[256];
    snprintf(name, sizeof(name), "%s", p->name);
    name[ending_of(name) - name] = '\0';
    to->what = what;
    to->name = name;
    to->unnamed = !*p->path;
    to->path = p->path;
}

/* ---- opening and closing ------------------------------------------------ */

/* The one with that name, or with a file that has that path. */
static struct paper *find(const struct paper_kind *kind, const char *name,
                          const char *path)
{
    for (struct paper *p = papers; p; p = p->next)
        if (p->kind == kind && (name ? compare(p->name, name) == 0
                                     : same_path(p->path, path)))
            return p;
    return 0;
}

void paper_init(struct paper *p, const struct paper_kind *kind,
                const char *path)
{
    memset(p, 0, sizeof(*p));
    p->kind = kind;
    p->what = kind->what;
    p->ending = kind->ending;
    snprintf(p->path, sizeof(p->path), "%s", path);
    snprintf(p->name, sizeof(p->name), "%s",
             *path ? name_of(path) : "Untitled");
    for (int i = 2; !*path && find(kind, p->name, 0); i++)
        snprintf(p->name, sizeof(p->name), "Untitled %d", i);
    if (*path)
        look_up(path, &p->entry);
}

void paper_opened(struct paper *p, struct window *w)
{
    p->w = w;
    p->next = papers;
    papers = p;
}

int paper_is_open(const struct paper_kind *kind, const char *path)
{
    struct paper *p = find(kind, 0, path);
    struct dir_entry now;
    if (p && !kind->is_changed(p->w) && look_up(path, &now) &&
        is_other_file(p, &now) && close_window(p->w))
        p = 0;
    if (p)
        activate(p->w);
    else if (strlen(path) >= PATH_SIZE)
        ask(CAUTION, "The path of this file is too long.", "OK");
    else
        return 0;
    return 1;
}

static int would_be_lost(const struct paper *p)
{
    return p->kind->is_changed(p->w) &&
           (*p->path || !p->kind->is_empty(p->w));
}

int paper_may_close(struct paper *p)
{
    look_for_file(p);
    if (!would_be_lost(p))
        return 1;
    activate(p->w);
    int answer = ask_about("Save changes to ", p->name, "?",
                           "Save|Don't Save|Cancel");
    return answer == 1 || (answer == 0 && paper_save(p));
}

void paper_closed(struct paper *p)
{
    struct paper **place = &papers;
    while (*place != p)
        place = &(*place)->next;
    *place = p->next;
}

int papers_changed(void)
{
    for (struct paper *p = papers; p; p = p->next)
        if (would_be_lost(p))
            return 1;
    return 0;
}

void path_changed(const char *from, const char *to)
{
    for (struct paper *p = papers; p; p = p->next) {
        /* Is it the file itself, or a folder that it is in? */
        if (!rest_of_path(p->path, from))
            continue;
        if (to && follow(p->path, from, to)) {
            set_name(p, p->path);
        } else {                /* now it is only here */
            *p->path = '\0';
            p->kind->set_saved(p->w, 0);
        }
        paper_title(p);
    }
    if (to) {
        programs_follow(from, to);
        pages_follow(from, to);
    }
}
