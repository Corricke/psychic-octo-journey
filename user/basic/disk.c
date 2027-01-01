#include "../lib.h"
#include "../screen.h"
#include "disk.h"

#define PATH_SIZE 766           /* the longest path that the kernel takes */

static const char *wrong(int number, const char *name, const char *what)
{
    static char sentence[120];
    char text[BASIC_NAME];
    basic_name(text, name);
    snprintf(sentence, sizeof(sentence), "%d %s %s", number, text, what);
    return sentence;
}

/* ---- looking ------------------------------------------------------------ */

static struct dir_entry entry;          /* what has been found */

/* Is there something of that name in a folder? -1 if that can't be read. */
static int look(const char *folder, const char *name)
{
    unsigned pos = 0;
    int got;
    while ((got = list_dir(folder, &pos, &entry)) == 1)
        if (same_name(entry.name, name))
            return 1;
    return got;
}

/* Can a file have this name? */
static int is_possible(const char *name)
{
    size_t n = strlen(name);
    for (const char *at = name; *at; at++)
        if (strchr("\"*:<>?\\|", *at) || (unsigned char)*at < ' ')
            return 0;
    return n && name[n - 1] != '.' && name[n - 1] != ' ';
}

/*
 * The kernel can't open this one, and for another reason than that its folder
 * hasn't got it. Is there a file, then, that can't be read now? No, if one of
 * its folders isn't there, if it is a folder itself, or if no file can have
 * such a name. But if in doubt: yes. Who hears no may write a new one there.
 * If the kernel can't write it either, `reason` is the number for that.
 */
static int reason;

static int may_be_there(const char *path)
{
    static char folder[PATH_SIZE], name[PATH_SIZE];
    const char *at = path, *end = path;
    int got;
    reason = BAD_NAME;
    if (strlen(path) >= PATH_SIZE)
        return 0;
    reason = NOT_ALLOWED;
    for (; *end; at = end + 1) {
        for (end = at; *end && *end != '/'; end++)
            ;
        snprintf(folder, (size_t)(at - path) + 1, "%s", path);
        snprintf(name, (size_t)(end - at) + 1, "%s", at);
        if (!*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
            continue;
        got = look(folder, name);
        if (got < 0)
            reason = DISK_ERROR;
        else if (*end && (!got || !entry.is_dir))
            reason = NO_FOLDER;
        else if (!got && !is_possible(name))
            reason = BAD_NAME;
        if (got <= 0)
            return got < 0;
        if (!entry.is_dir)
            return !*end;       /* there is nothing inside of a file */
    }
    return 0;
}

/* To read it. E_MISSING if there is no such file, or -1 if that can't be read,
 * which is something else. */
static int open_there(const char *path)
{
    int fd = open(path, O_TRY);
    return fd == -1 && !may_be_there(path) ? E_MISSING : fd;
}

/* ---- what belongs to OctoOS --------------------------------------------- */

/* The place on the disk where a folder begins, which its entry "." tells. 0
 * for the first one, that all others are in, or -1. */
static int place_of(const char *folder)
{
    unsigned pos = 0;
    int got = list_dir(folder, &pos, &entry);
    return got <= 0 ? got :
           strcmp(entry.name, ".") == 0 ? (int)entry.start : 0;
}

/* Is that in /bin, or in a folder there? A path can go there in many ways, such
 * as /examples/../BIN/ls, or from the current directory. -1 if that can't be
 * found out. */
static int is_in_bin(const char *path)
{
    static char folder[PATH_SIZE + 4];
    int got = look("/", "bin"), bin = (int)entry.start, place;
    size_t n = strlen(path);
    if (got <= 0)
        return got;
    while (n && path[n - 1] != '/')
        n--;
    snprintf(folder, n ? n + 1 : 2, "%s", n ? path : ".");
    /* If this gets too long, the kernel says no. */
    while ((place = place_of(folder)) > 0 && place != bin)
        memcpy(folder + strlen(folder), "/..", 4);
    return place > 0 ? 1 : place;
}

/* The sentence for that, if a program can't change this file, or null. */
static const char *refused(const char *path, const char *name,
                           const char *what)
{
    int in_bin = is_in_bin(path);
    return in_bin > 0 ? "70 programs in BASIC can't change what is in /bin." :
           in_bin < 0 ? wrong(DISK_ERROR, name, what) : 0;
}

/* ---- for the host ------------------------------------------------------- */

int disk_exists(const char *path)
{
    int fd = open_there(path);
    if (fd >= 0)
        close(fd);
    return fd != E_MISSING;
}

const char *disk_read(const char *path, const char *name, struct basic *b)
{
    static char piece[4096];
    int fd = open_there(path), n = 1, goes_on = 1;
    if (fd == E_MISSING)
        return "";
    while (fd >= 0 && goes_on && n > 0) {
        n = read(fd, piece, sizeof(piece));
        goes_on = n <= 0 || basic_take(b, piece, n);
    }
    if (fd >= 0)
        close(fd);
    return fd < 0 || n < 0 ? wrong(DISK_ERROR, name, "can't be read.") : 0;
}

/* This couldn't be saved. The kernel doesn't tell whether that is because the
 * disk is full, but it is as empty now as before. */
static int is_full(int n)
{
    struct machine m;
    return machine_info(&m) == 0 && m.disk_free < (unsigned)n / 1024 + 64;
}

/* The file gets all of it when it is closed, or nothing. */
const char *disk_write(const char *path, const char *name, const char *bytes,
                       int n, int add)
{
    static const char what[] = "couldn't be saved.";
    int fd = open(path, add ? O_APPEND : O_WRONLY), saved;
    if (fd < 0) {
        may_be_there(path);
        return wrong(reason, name, what);
    }
    const char *no = refused(path, name, what);
    if (no || !bytes) {
        discard(fd);
        return no;
    }
    saved = (write(fd, bytes, n) == n) & (close(fd) == 0);
    return saved ? 0 : wrong(is_full(n) ? DISK_FULL : DISK_ERROR, name, what);
}

const char *disk_remove(const char *path, const char *name)
{
    static const char what[] = "couldn't be deleted.";
    if (!disk_exists(path))
        return "";
    const char *no = refused(path, name, what);
    return no || remove(path) == 0 ? no : wrong(NOT_ALLOWED, name, what);
}
