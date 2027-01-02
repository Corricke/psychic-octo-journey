#include "desktop.h"
#include "disk.h"
#include "../picture/picture.h"

/* Paths, and what the windows with files do on the disk. */

/* ---- paths -------------------------------------------------------------- */

const char *rest_of_path(const char *path, const char *folder)
{
    if (!folder[1])
        return path[1] ? path : "";
    while (*folder)
        if (lower(*path++) != lower(*folder++))
            return 0;
    return !*path || *path == '/' ? path : 0;
}

int same_path(const char *a, const char *b)
{
    const char *rest = rest_of_path(a, b);
    return rest && !*rest;
}

const char *name_of(const char *path)
{
    return path[1] ? last_name(path) : "OctoOS";
}

void folder_around(char folder[PATH_SIZE], const char *path)
{
    snprintf(folder, PATH_SIZE, "%s", path);
    folder[max((int)(last_name(path) - path) - 1, 1)] = '\0';
}

int follow(char path[PATH_SIZE], const char *from, const char *to)
{
    static char new[PATH_SIZE];
    const char *rest = rest_of_path(path, from);
    if (!rest || strlen(to) + strlen(rest) >= PATH_SIZE)
        return 0;
    snprintf(new, sizeof(new), "%s%s", to, rest);
    memcpy(path, new, sizeof(new));
    return 1;
}

static const char *reason = "";         /* for why() */
static const char too_long[] =
    "The names of the folders around it are too long.";
static const char no_folder[] = "The folder isn't there any more.";
static const char damaged[] = "Something is wrong with the disk.";
static const char taken[] = "There is something of that name already.";
static int failed(void);

const char *trim(char *name)
{
    for (size_t n = strlen(name); n && name[n - 1] == ' '; )
        name[--n] = '\0';
    while (*name == ' ')
        name++;
    return name;
}

int is_name(const char *name)
{
    int bad = 0;
    for (; *name; name++)
        bad |= strchr("\"*/:<>?\\|", *name) || (*name == '.' && !name[1]);
    if (bad)
        reason = "A name can't contain any of these:\n\" * / : < > ? \\ |\n"
                 "It can't end with a dot either.";
    return !bad;
}

int join(char path[PATH_SIZE], const char *folder, const char *name)
{
    size_t n = strlen(folder);
    if (n == 1)
        n = 0;
    if (n + 1 + strlen(name) >= PATH_SIZE) {
        reason = too_long;
        return 0;
    }
    memmove(path, folder, n);
    snprintf(path + n, PATH_SIZE - n, "/%s", name);
    return 1;
}

/* How long a name is without " copy" or " copy 2" at its end. */
static int without(const char *name, int length, const char *more)
{
    int end = length, n = (int)strlen(more);
    while (end > 0 && name[end - 1] >= '0' && name[end - 1] <= '9')
        end--;
    if (end == length || end == 0 || name[--end] != ' ')
        end = length;
    return n && end > n && memcmp(name + end - n, more, (size_t)n) == 0
           ? end - n : length;
}

/* Is there nothing of that name? Else `reason` may say that the disk can't
 * tell. */
static int is_missing(const char *path)
{
    forget();
    int fd = open(path, O_TRY);
    if (fd == E_MISSING)
        return 1;
    reason = taken;
    if (fd >= 0)
        close(fd);
    else
        failed();
    return 0;
}

int new_path(char path[PATH_SIZE], const char *folder, const char *name,
             const char *more, int is_folder)
{
    char new[NAME_SIZE], end[40], number[12] = "";
    const char *ending = is_folder ? "" : ending_of(name);
    int length = without(name, (int)(strlen(name) - strlen(ending)), more);
    /* If that is gone, each name there would look like a taken one. */
    if (!folder_exists(folder)) {
        reason = no_folder;
        return 0;
    }
    for (int n = 2; n < 1000; n++) {
        snprintf(end, sizeof(end), "%s%s%s", more, number, ending);
        int keep = NAME_SIZE - 1 - (int)strlen(end);
        if (keep > length)
            keep = length;
        while (keep > 0 && (name[keep] & 0xC0) == 0x80)
            keep--;
        memcpy(new, name, (size_t)keep);
        snprintf(new + keep, NAME_SIZE - (size_t)keep, "%s", end);
        if (!join(path, folder, new))
            return 0;
        if (is_missing(path))
            return 1;
        if (reason == damaged)          /* and each try can take seconds */
            return 0;
        snprintf(number, sizeof(number), " %d", n);
    }
    reason = "No name could be found for it.";
    return 0;
}

/* ---- what goes wrong ---------------------------------------------------- */

const char *why(void)
{
    return reason;
}

static int contains(const char *text, const char *part)
{
    size_t length = strlen(text), n = strlen(part);
    for (; length >= n; text++, length--)
        if (memcmp(text, part, n) == 0)
            return 1;
    return 0;
}

static const char no_letters[] =
    "OctoOS doesn't know all letters of that name.";
static const char long_name[] = "This name is too long.";
static const char no_room[] = "There is no room for more in this folder.";
static const char into_itself[] = "A folder can't go into itself.";
static const char gone[] = "It isn't there any more.";
static const char for_trash[] = "This name belongs to the trash.";
static const char locked[] = "It is protected against changes.";
static const char not_empty[] = "There is still something in it.";
static const char memory[] = "There isn't enough memory.";

int is_for_trash(const char *path)
{
    if (compare(path, TRASH) != 0)
        return 0;
    reason = for_trash;
    return 1;
}

int because(const char *sentence)
{
    reason = sentence;
    return 0;
}

int no_memory(void)
{
    return because(memory);
}

const char *kernel_says(void)
{
    static const struct {
        const char *said, *means;
    } words[] = {
        { "of that name", taken }, { "already exists", taken },
        { "file there is read-only", taken },
        { "current directory", "The Terminal is in this folder now." },
        { "a running program", "A running program works in it." },
        { "being written", "A program is still writing a file in it." },
        { "can't be typed", no_letters }, { "read-only", locked },
        { "inside it", into_itself }, { "name too long", long_name },
        { "too long", too_long },
        { "memory", memory },
        { "only be read",
          "The disk can only be read. Perhaps it is write-protected." },
        { "disk full", "The disk is full, or something is wrong with it." },
        { "directory full", no_room }, { "not empty", not_empty },
        { "in the path", no_folder },
        { "no such", gone }, { "not a directory", gone },
        { "error", damaged }, { "damaged", damaged },
    };
    static char other[200];
    char said[1000];
    int n = 0;
    last_message(said, sizeof(said));
    if (!*said)
        return "";
    if (contains(said, "may be half moved, look"))
        return "Something is wrong with the disk. It may be in both places "
               "now: move it once more.";

    /* Leave out the parts that have a path in them. A name on the disk can't
     * have a colon and a space. */
    for (const char *s = said, *end; *s; s = end) {
        int path = 0;
        for (end = s; *end && *end != '\n' && !(*end == ':' && end[1] == ' ');
             end++)
            path |= *end == '/';
        if (!path)
            for (; s < end && n < (int)sizeof(other) - 1; s++)
                other[n++] = *s;
        while (*end == ':' || *end == ' ' || *end == '\n')
            end++;
    }
    other[n] = '\0';

    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); i++)
        if (contains(other, words[i].said))
            return words[i].means;
    /* This is said in one part with the path. */
    if (contains(said, " is read-only\n"))
        return locked;
    return n ? other : "It isn't possible.";
}

/* The kernel has said why it couldn't do something. Always 0. */
static int failed(void)
{
    reason = kernel_says();
    if (!*reason)
        reason = "It isn't possible.";
    return 0;
}

void forget(void)
{
    char text[4];
    last_message(text, sizeof(text));
}

void add_to_report(struct report *r, const char *path, int ok)
{
    if (ok) {
        r->done++;
    } else if (!r->failed++) {
        snprintf(r->name, sizeof(r->name), "%s", name_of(path));
        snprintf(r->why, sizeof(r->why), "%s", why());
    }
}

int is_dots(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

int folder_exists(const char *path)
{
    static struct dir_entry e;
    unsigned pos = 0;
    forget();
    if (list_dir(path, &pos, &e) >= 0)
        return 1;
    failed();
    return reason == gone ? 0 : -1;
}

int look_up(const char *path, struct dir_entry *e)
{
    char folder[PATH_SIZE];
    const char *name = last_name(path);
    int found = 0;
    folder_around(folder, path);
    /* Linux may have made two names that only differ in the case of a letter
     * outside ASCII. */
    for (int exact = 1; exact >= 0 && !found; exact--) {
        unsigned pos = 0;
        while (!found && list_dir(folder, &pos, e) == 1)
            found = (exact ? strcmp(e->name, name)
                           : compare(e->name, name)) == 0;
    }
    forget();
    return found;
}

/* Any sum would do (this is FNV-1a). */
static unsigned add_up(unsigned mark, const void *data, size_t n)
{
    for (const unsigned char *p = data; n; n--)
        mark = (mark ^ *p++) * 16777619;
    return mark;
}

unsigned entry_mark(unsigned mark, const char *name,
                    const struct dir_entry *e)
{
    mark = add_up(mark, name, strlen(name) + 1);
    return add_up(mark, &e->is_dir, sizeof(*e) - sizeof(e->name));
}

int is_unchanged(const struct dir_entry *a, const struct dir_entry *b)
{
    /* A time has steps of two seconds. But whoever writes a file puts it in
     * another place on the disk, or only adds to it, and then the size is
     * another one. */
    return a->start == b->start && a->size == b->size &&
           a->second == b->second && a->minute == b->minute &&
           a->hour == b->hour && a->day == b->day && a->month == b->month &&
           a->year == b->year;
}

char *read_all(const char *path, int *size)
{
    struct dir_entry e;
    int fd, got = -1;
    forget();
    if ((fd = open(path, O_RDONLY)) < 0) {
        failed();
        return 0;
    }
    e.size = 0;
    look_up(path, &e);
    char *s = e.size < 0x7FFFFFFF ? malloc(e.size + 1) : 0;
    forget();
    if (!s)
        no_memory();
    else if ((got = read(fd, s, (int)e.size)) < 0)
        failed();
    close(fd);
    if (got < 0) {
        free(s);
        return 0;
    }
    s[got] = '\0';
    *size = got;
    return s;
}

/* ---- a walk through a folder -------------------------------------------- */

/*
 * All that is in a folder, and in the folders there, as deep as they go. No
 * function calls itself for that, as the stack is small. What was found last
 * may be deleted before the next step, and somebody else may change anything:
 * what is left keeps its place in its folder.
 */
struct walk {
    char path[PATH_SIZE];       /* what this step is about */
    size_t top;                 /* the length of the first folder's path */
    int depth;                  /* so many folders further down */
    enum step {
        FIRST, A_FILE,
        INTO,                   /* a folder, before all that is in it, */
        OUT_OF,                 /* and once more after that */
        LOST,                   /* here it can't go on, but further up */
        LAST
    } step;
    struct dir_entry e;
    unsigned pos[PATH_SIZE / 2];        /* where to go on, at each depth */
};

static void walk_into(struct walk *w, const char *folder)
{
    memset(w, 0, sizeof(*w));
    snprintf(w->path, sizeof(w->path), "%s", folder);
    w->top = strlen(w->path);
}

static enum step next_step(struct walk *w)
{
    int got = 0;
    forget();
    if (w->step == A_FILE || w->step == OUT_OF)
        last_name(w->path)[-1] = '\0';
    if (w->step != LOST)
        while ((got = list_dir(w->path, &w->pos[w->depth], &w->e)) == 1)
            if (!is_dots(w->e.name))
                break;
    if (got < 0)
        failed();
    if (got == 1 && !join(w->path, w->path, w->e.name))
        got = -1;
    if (got == 1 && w->e.is_dir)
        w->pos[++w->depth] = 0;
    if (got)
        return w->step = got < 0 ? LOST : w->e.is_dir ? INTO : A_FILE;
    if (w->depth == 0)
        return w->step = LAST;
    w->depth--;
    return w->step = OUT_OF;
}

/* Is this step about something that no other was about? */
static int is_next(const struct walk *w)
{
    return w->step == A_FILE || w->step == INTO;
}

/* Don't look into the folder of this step. */
static void walk_past(struct walk *w)
{
    w->depth--;
    w->step = OUT_OF;
}

/* All that follows is only done for one window at a time (see begin_work in
 * files.c), so it shares its memory. */
static struct walk here, all;
static union {
    char part[16384];           /* of a file that is copied */
    unsigned char begins[65536 / 8];    /* a bit for each place on the disk:
                                 * something in the folder begins there */
} room;

int measure(const char *folder, struct contents *c, may_go_on *go_on)
{
    memset(c, 0, sizeof(*c));
    walk_into(&here, folder);
    while (next_step(&here) != LAST) {
        unsigned size = here.step == A_FILE ? here.e.size : 0;
        if (!is_next(&here))
            continue;
        if (!go_on(here.path, ONE))
            return -1;
        c->count++;
        c->bytes += size;
        c->parts += part_of(size);
        c->mark = entry_mark(c->mark, here.path + here.top, &here.e);
    }
    return 1;
}

/* ---- looking into files ------------------------------------------------- */

int kind_by_name(const char *name)
{
    static const char texts[] =
        " txt md c h asm s py sh cfg conf ini log css js json xml ";
    static const char others[] =
        " bin img o a com exe ico zip gz wav mp3 ";
    char word[20];
    const char *ending = ending_of(name);
    if (!*ending)
        return 0;
    snprintf(word, sizeof(word), " %s ", ending + 1);
    for (char *s = word; *s; s++)
        *s = lower(*s);
    if (strcmp(word, " elf ") == 0)
        return PROGRAM;
    if (strcmp(word, " bmp ") == 0)
        return PICTURE_FILE;
    if (contains(" gif png jpg jpeg ", word))
        return WEB_PICTURE;
    if (strcmp(word, " bas ") == 0)
        return BASIC_FILE;
    if (strcmp(word, " html ") == 0 || strcmp(word, " htm ") == 0)
        return WEB_FILE;
    if (strcmp(word, " pdf ") == 0)
        return PDF_FILE;
    if (contains(" sheet csv ", word))
        return SHEET_FILE;
    return contains(texts, word) ? TEXT_FILE
                                 : contains(others, word) ? OTHER_FILE : 0;
}

int kind_by_look(const char *path)
{
    static const char unknown[] =
        "OctoOS only knows texts, sheets, pages, programs, and pictures (.gif, "
        ".png, .jpg and .bmp).";
    static const char for_others[] =
        "OctoOS can make PDF files for other computers, but not show them.";
    char text[512];
    if (same_path(path, HISTORY))
        return WEB_FILE;
    int named = kind_by_name(last_name(path));
    if (named == PDF_FILE || named == OTHER_FILE) {
        reason = named == PDF_FILE ? for_others : unknown;
        return named;
    }
    forget();
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        failed();
        return -1;
    }
    int n = read(fd, text, sizeof(text));       /* it has this already */
    close(fd);
    if (n >= 4 && memcmp(text, "\x7F" "ELF", 4) == 0)
        return PROGRAM;
    /* The number at 14 is the length of what follows, see bmp.c. */
    if (n >= 18 && memcmp(text, "BM", 2) == 0 && text[14] >= 12 &&
        !text[15] && !text[16] && !text[17])
        return PICTURE_FILE;
    if (n >= 5 && memcmp(text, "%PDF-", 5) == 0) {
        reason = for_others;
        return PDF_FILE;
    }
    int kind = picture_kind(text, n);
    if (kind && kind != PICTURE_BMP)
        return WEB_PICTURE;
    /* Texts have no other control characters than these. Which letters the
     * bytes from 0x80 on are doesn't matter. */
    for (int i = 0; i < n; i++) {
        if ((unsigned char)text[i] < ' ' &&
            (!text[i] || !strchr("\t\n\f\r\x1b", text[i]))) {
            reason = unknown;
            return OTHER_FILE;
        }
    }
    return TEXT_FILE;
}

/* ---- changing something ------------------------------------------------- */

int make_folder(const char *path)
{
    forget();
    return make_dir(path) == 0 || failed();
}

int remove_empty(const char *folder)
{
    forget();
    return remove(folder) == 0 || failed();
}

int give_name(const char *path, const char *new_path)
{
    if (is_for_trash(new_path))
        return 0;
    /* The kernel would move it into a folder of that name. */
    if (compare(path, new_path) != 0 && folder_exists(new_path) == 1) {
        reason = taken;
        return 0;
    }
    forget();
    if (rename(path, new_path) == 0)
        return 1;
    failed();
    return reason == taken || reason == no_letters || reason == long_name ||
           reason == too_long || reason == no_room ? 0 : -1;
}

int is_into_itself(const char *folder, const char *path)
{
    return rest_of_path(folder, path) != 0 && !because(into_itself);
}

static int may_be_short(const char *name)
{
    while (*name && !(*name >= 'a' && *name <= 'z'))
        name++;
    return !*name;
}

int move_into(const char *folder, const char *path, int is_folder,
              char to[PATH_SIZE])
{
    static char inside[PATH_SIZE];
    static struct dir_entry e;
    unsigned start = 0, pos = 0;
    const char *name = last_name(path);
    if (is_folder && is_into_itself(folder, path))
        return 0;
    /* Without the dot, a folder that is gone would be taken for a new name
     * of what is moved. */
    if (!join(inside, folder, ".") || !join(to, folder, name) ||
        is_for_trash(to))
        return 0;
    /* A name that can't be shown has a short one that somebody has made up. So
     * it may look as if it was taken and isn't, and then it gets another
     * one. */
    int is_free = !may_be_short(name) || is_missing(to);
    if (!is_free && look_up(path, &e))
        start = e.start;
    forget();
    if ((is_free || start) && rename(path, inside) == 0) {
        while (start && list_dir(folder, &pos, &e) == 1)
            if (e.start == start)
                return join(to, folder, e.name) ? 2 : 0;
        return 1;
    }
    if (is_free || start)
        failed();
    if (reason != taken || compare(folder, TRASH) != 0)
        return 0;
    if (!new_path(to, folder, name, "", is_folder))
        return 0;
    forget();
    return rename(path, to) == 0 || failed();
}

/* ---- copying ------------------------------------------------------------ */

/* Whatever goes wrong, only a complete file gets its name: with close. Until
 * then its folder can't be moved, so a small one is made without a break. */
int copy_file(const char *path, const char *to, unsigned size, int look,
              may_go_on *go_on)
{
    int n, go = go_on(path, part_of(size % sizeof(room.part)));
    if (!go)
        return -1;
    forget();
    int in = open(path, O_RDONLY);
    if (in < 0)
        return failed();
    int out = open(to, O_WRONLY);
    if (out < 0)
        failed();
    while (out >= 0 && (n = read(in, room.part, sizeof(room.part))) != 0) {
        if (n < 0)
            failed();
        if (n < 0 ||
            (n == (int)sizeof(room.part) && !(go = go_on(path, n / 1024)))) {
            discard(out);
            out = -1;
            break;
        }
        forget();
        if (write(out, room.part, n) != n)
            break;                      /* close says why */
    }
    close(in);
    if (out < 0)
        return go ? 0 : -1;

    /* While a large file was copied, somebody may have made one there. */
    if ((look || size > sizeof(room.part)) && !is_missing(to)) {
        discard(out);
        return 0;
    }
    return close(out) == 0 || failed();
}

/* What the copy of a folder has made so far, the newest first. If it has to
 * go away again, only that does: somebody else may have put something there
 * meanwhile. */
static struct made {
    struct made *before;
    char path[];
} *made;
static int made_count, made_parts;      /* so much work it was */

static void drop_newest(void)
{
    struct made *newest = made;
    made = newest->before;
    free(newest);
}

static int make_one(const char *path, const char *to, int is_folder,
                    unsigned size, may_go_on *go_on)
{
    size_t length = strlen(to) + 1;
    struct made *new = malloc(sizeof(*new) + length);
    if (!new)
        return no_memory();
    /* A look for each file would take a third of the time, only to see that
     * nothing is in a folder that wasn't there before. */
    int ok = !is_folder ? copy_file(path, to, size, 0, go_on) :
             go_on(path, ONE) ? make_folder(to) : -1;
    if (ok <= 0) {
        free(new);
        return ok;
    }
    memcpy(new->path, to, length);
    new->before = made;
    made = new;
    made_count++;
    made_parts += part_of(size);
    return 1;
}

int copy_folder(const char *path, const char *to, may_go_on *go_on)
{
    static char place[PATH_SIZE];
    made_count = made_parts = 0;
    walk_into(&here, path);
    int ok = make_one(path, to, 1, 0, go_on);
    while (ok > 0 && next_step(&here) != LAST) {
        if (is_next(&here))
            ok = join(place, to, here.path + here.top + 1)
                 ? make_one(here.path, place, here.e.is_dir, here.e.size, go_on)
                 : 0;
        else if (here.step == LOST)
            ok = 0;
    }
    if (!ok && (reason == gone || reason == no_folder))
        reason = "Something in it has changed meanwhile.";
    while (ok > 0 && made)
        drop_newest();
    return ok;
}

int take_back(may_go_on *go_on)
{
    static char text[300];
    int ok = 1, disk_works = 1;
    snprintf(text, sizeof(text), "%s", reason);
    for (; made && disk_works; drop_newest()) {
        /* A large file goes away as fast as a small one. */
        int part = made_parts / made_count--;
        made_parts -= part;
        go_on(made->path, -part);
        forget();
        if (remove_any(made->path) == 0) {
            path_changed(made->path, 0);
            continue;
        }
        failed();
        disk_works = reason != damaged;     /* else each try takes seconds */
        if (!ok)
            continue;
        ok = 0;
        if (reason == gone || reason == no_folder)
            snprintf(text, sizeof(text), "The copy has been moved or changed."
                     "\nIt isn't complete.");
        else
            snprintf(text, sizeof(text), "A part of the copy is still there."
                     "\n%s", reason == not_empty
                     ? "There is something else in it now." : reason);
    }
    while (made)
        drop_newest();
    reason = text;
    return ok;
}

/* ---- deleting ----------------------------------------------------------- */

static void delete_one(const char *path, struct report *r)
{
    forget();
    int ok = remove_any(path) == 0 || failed();
    /* This folder is there because of something in it, which the report has,
     * or somebody else was faster. */
    if (!ok && ((reason == not_empty && r->failed) || reason == gone ||
                reason == no_folder))
        return;
    add_to_report(r, path, ok);
    if (ok)
        path_changed(path, 0);
}

int delete_inside(const char *folder, struct report *r, may_go_on *go_on)
{
    walk_into(&here, folder);
    while (next_step(&here) != LAST) {
        if (here.step == LOST) {
            if (reason != gone)
                add_to_report(r, here.path, 0);
        } else if (here.step != INTO) {
            if (!go_on(here.path, ONE))
                return -1;
            delete_one(here.path, r);
        }
    }
    return 1;
}

int delete_all(const char *path, int is_folder, struct report *r,
               may_go_on *go_on)
{
    if ((is_folder && delete_inside(path, r, go_on) < 0) || !go_on(path, ONE))
        return -1;
    delete_one(path, r);
    return 1;
}

enum { NONE, UNDONE, IMPOSSIBLE, STOPPED };

/* Look for one, and undo it. */
static int undo_half_move(const char *folder, int *count, struct report *r,
                          may_go_on *go_on)
{
    memset(room.begins, 0, sizeof(room.begins));
    *count = 0;
    walk_into(&here, folder);
    while (next_step(&here) != LAST) {
        if (!is_next(&here))
            continue;
        if (!go_on(here.path, ONE))
            return STOPPED;
        room.begins[here.e.start / 8] |=
            (unsigned char)(1 << here.e.start % 8);
        ++*count;
    }

    walk_into(&all, "/.");
    while (next_step(&all) != LAST) {
        const char *path = all.path + 2;
        unsigned start = all.e.start;
        if (!is_next(&all))
            continue;
        if (same_path(path, folder)) {
            walk_past(&all);
            continue;
        }
        if (!start || !(room.begins[start / 8] >> start % 8 & 1)) {
            if (!go_on(path, ONE))
                return STOPPED;
            continue;
        }
        /* No go_on from here on: what was found has to be still so. */
        walk_into(&here, folder);
        while (next_step(&here) != LAST)
            if (is_next(&here) && here.e.start == start)
                break;
        if (here.step == LAST)
            continue;                   /* somebody else has moved it */

        int ok = 0;
        reason = damaged;               /* if two different ones share it */
        forget();
        if (here.e.is_dir == all.e.is_dir && here.e.size == all.e.size)
            ok = rename(here.path, path) == 0 || failed();
        if (ok)
            path_changed(here.path, path);
        else
            add_to_report(r, here.path, 0);
        return ok ? UNDONE : IMPOSSIBLE;
    }
    return NONE;
}

/*
 * A move writes the new name before it takes away the old one, so if the power
 * fails between them, both are there for the same contents (kernel/fat.c), and
 * deleting one would take those from the other. The same move back takes only
 * the name away, and puts the ".." of a folder right.
 */
int undo_half_moves(const char *folder, struct report *r, may_go_on *go_on)
{
    int found, count;
    do
        found = undo_half_move(folder, &count, r, go_on);
    while (found == UNDONE);
    return found == NONE ? count : 0;
}
