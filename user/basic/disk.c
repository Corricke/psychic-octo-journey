#include "../lib.h"
#include "../screen.h"
#include "disk.h"

static char sentence[120];

/* With the name, but not all of it if it is very long. */
static const char *wrong(const char *name, const char *what)
{
    char text[48];
    snprintf(text, sizeof(text), "%s", name);
    snprintf(sentence, sizeof(sentence), "%s %s", text, what);
    return sentence;
}

/* ---- what belongs to OctoOS --------------------------------------------- */

/* By the place on the disk where a folder begins, which its entry "." tells.
 * 0 for the first one, that all others are in. */
static unsigned place_of(const char *folder)
{
    struct dir_entry e;
    unsigned pos = 0;
    return list_dir(folder, &pos, &e) == 1 && strcmp(e.name, ".") == 0 ?
        e.start : 0;
}

/* Is that in /bin, or in a folder there? A path can go there in many ways, such
 * as /examples/../BIN/ls, or from the current directory. Its folder is there,
 * as the kernel has found something. */
static int is_in_bin(const char *path)
{
    static char folder[1000];   /* a path has up to 765 bytes */
    unsigned place;
    int n = (int)strlen(path);
    while (n && path[n - 1] != '/')
        n--;
    snprintf(folder, sizeof(folder), "%s", n ? path : ".");
    folder[n ? n : 1] = '\0';
    while ((place = place_of(folder)) != 0) {
        if (place == place_of("/bin"))
            return 1;
        n = (int)strlen(folder);
        if (n + 4 > (int)sizeof(folder))
            return 0;
        memcpy(folder + n, "/..", 4);
    }
    return 0;
}

static const char bin_only[] =
    "programs in BASIC can't change what is in /bin.";

/* ---- for the host ------------------------------------------------------- */

int disk_exists(const char *path)
{
    int fd = open(path, O_TRY);
    if (fd >= 0)
        close(fd);
    return fd >= 0;
}

const char *disk_read(const char *path, const char *name, struct basic *b)
{
    static char piece[4096];
    int fd = open(path, O_RDONLY), n = 1, goes_on = 1;
    while (fd >= 0 && goes_on && n > 0) {
        n = read(fd, piece, sizeof(piece));
        goes_on = n <= 0 || basic_take(b, piece, n);
    }
    if (fd >= 0)
        close(fd);
    return fd < 0 || n < 0 ? wrong(name, "can't be read.") : 0;
}

/* The file gets all of it when it is closed, or nothing. */
const char *disk_write(const char *path, const char *name, const char *bytes,
                       int n, int add)
{
    int fd = open(path, add ? O_APPEND : O_WRONLY), saved = 0;
    if (fd >= 0 && is_in_bin(path)) {
        discard(fd);
        return bin_only;
    }
    if (fd >= 0 && !bytes)
        saved = discard(fd) == 0;
    else if (fd >= 0)
        saved = (write(fd, bytes, n) == n) & (close(fd) == 0);
    return saved ? 0 : wrong(name, "couldn't be saved.");
}

const char *disk_remove(const char *path, const char *name)
{
    if (is_in_bin(path))
        return bin_only;
    return remove(path) == 0 ? 0 : wrong(name, "couldn't be deleted.");
}
