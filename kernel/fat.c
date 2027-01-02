#include "fat.h"
#include "fatname.h"
#include "disk.h"
#include "heap.h"
#include "console.h"
#include "string.h"
#include "utf8.h"

/*
 * Changes are ordered so that stopping halfway, through a power cut or
 * errors that don't go away, never loses a file. At worst it leaves, until
 * fat_check puts that right at the next start,
 *
 *  - some clusters marked used that no file owns, or the FAT copies differing;
 *  - after fat_rename, one file with both its old and its new name. They
 *    share the data, so changing or removing one of them would ruin the
 *    other;
 *  - the ".." of a directory that was being moved leading to where it was
 *    to go;
 *
 * and, as it does no harm,
 *
 *  - a file that something was being added to with clusters behind its end:
 *    they are its own, and go when it goes or when more is added to it;
 *  - parts of a long name without their file, or a file that was being
 *    renamed with only its short name (or, if the checksums happen to
 *    agree, with a long one that is half old and half new);
 *  - two empty files instead of one that was being moved.
 *
 * New data is written before a directory entry points at it, and old
 * clusters are freed only after nothing points at them any more. A drive
 * can put off writing and change the order, so it has to finish everything
 * at each of these steps: disk_sync says so for data and the FAT, and
 * dir_write for every sector of a directory. If a write to a directory
 * fails and others still work, the ones before it are undone.
 *
 * The BIOS can't pass that on to a drive. So on a USB stick a power cut, but
 * not an error, can do worse if the stick changes the order.
 *
 * Files are read and written in pieces, and between two of them others can do
 * anything here, or fail with it. That does no harm, as
 *
 *  - a piece ends with disk_sync, so nothing of it is only in fat_buf or in
 *    the drive's memory, where somebody else's error would lose it;
 *  - the clusters of a file that is being written are marked used, and no
 *    entry points at them before all of them are on the disk;
 *  - what a file held when it was opened for reading is never written over.
 *    If its last name goes, its clusters are freed when the last reader is
 *    done (after a power cut before that, they are some that no file owns).
 *    Adding to a file changes only what comes behind its last full cluster,
 *    and puts a copy of the rest there.
 */

#define SECTOR_SIZE 512
#define NO_SECTOR   0xFFFFFFFFu

#define ENTRIES_PER_SECTOR (SECTOR_SIZE / 32)
#define DIR_MAX_ENTRIES    65536u       /* FAT's own limit */
#define DELETED            0xE5         /* first byte of an unused entry */

#define CLUSTER_FREE 0x0000
#define NOWHERE      0x0001     /* no cluster has this number */
#define CLUSTER_BAD  0xFFF7     /* never to be used */
#define CLUSTER_EOC  0xFFFF
#define IS_EOC(c)    ((c) >= 0xFFF8)

/* A position in a directory: the fixed root area when cluster == 0, a
 * cluster chain otherwise. */
struct dir_iter {
    uint16_t cluster;           /* current cluster (0 = root area) */
    uint32_t sector;            /* sector index within root/cluster */
    uint32_t entry;             /* entry index within sector */
    uint32_t visited;           /* clusters before this one */
};

/* Where a directory entry lives on disk, so it can be rewritten. */
struct loc {
    uint32_t lba;
    uint32_t off;
};

/* A file or directory that was found. */
struct found {
    struct dirent d;
    uint16_t dir;               /* the directory it is in */
    struct loc at;              /* its entry; lba 0 for the root itself */
    struct dir_iter pos;        /* the same place, for dir_next */
    struct dir_iter first;      /* its long name's first entry, or pos */
    int parts;                  /* how many entries that name has */
};

static struct {
    int mounted;
    uint32_t fat_lba;
    uint32_t fat_sectors;
    uint32_t num_fats;
    uint32_t root_lba;
    uint32_t root_sectors;
    uint32_t data_lba;
    uint32_t sectors_per_cluster;
    uint32_t max_cluster;       /* highest valid cluster number */
    uint32_t next_free;         /* where to start looking for a free one */
} fs;

/* cluster 0 stands for the root directory throughout this driver */
static uint16_t cwd_cluster;
static struct fat_hold *holds;  /* on directories that have to stay */
static struct fat_reader *readers;      /* of files, and so of their chains */
static char cwd_path[NAME_SIZE] = "/";

static uint8_t sector_buf[SECTOR_SIZE];

static uint8_t fat_buf[SECTOR_SIZE];    /* one sector of the FAT, */
static uint32_t fat_buf_sector;         /* this one, or NO_SECTOR */
static int fat_buf_changed;             /* and not yet on the disk */

static uint8_t dir_buf[SECTOR_SIZE];    /* one sector of a directory, */
static uint32_t dir_buf_lba;            /* this one, or NO_SECTOR */

/* Only during fat_check: the whole FAT, and what is known of each cluster. */
static uint16_t *table;
static uint8_t *marks;
static int unreadable;          /* and whether it couldn't read something */

static uint32_t changes;        /* so far, for fat_changes */

/* How many clusters are free? It takes a while to count them, so only once,
 * and then it is kept up to date. */
static enum { COUNT, KNOWN, UNREADABLE } free_state;
static uint32_t free_clusters;

static struct name long_name;   /* of what dir_next_file has found last */
static struct name wanted;      /* to look for, or to give to a file */

/* All writing except to the FAT goes through here. */
static int data_write(uint32_t lba, uint32_t count, const void *buf)
{
    dir_buf_lba = NO_SECTOR;
    return disk_write(lba, count, buf);
}

/* After an error: forget changes to the FAT that can't be written. What was
 * written may be gone too, if it was the drive that couldn't, so read it
 * again. */
static void fat_forget(void)
{
    fat_buf_sector = NO_SECTOR;
    fat_buf_changed = 0;
    free_state = COUNT;
}

/* Have the drive finish all that it was told to write. */
static int flush(void)
{
    if (disk_flush() == 0)
        return 0;
    fat_forget();
    return -1;
}

static int dir_write(uint32_t lba, const void *buf)
{
    changes++;                  /* every change of a file ends up here, too */
    if (free_state == UNREADABLE)
        free_state = COUNT;     /* perhaps it can be read by now */
    return data_write(lba, 1, buf) < 0 ? -1 : flush();
}

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | (p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int fat_mount(void)
{
    if (disk_read(0, 1, sector_buf) < 0)
        return -1;
    if (rd16(sector_buf + 510) != 0xAA55)
        return -1;

    uint32_t part_lba = 0, part_sectors = 0;
    for (int i = 0; i < 4; i++) {
        const uint8_t *e = sector_buf + 446 + i * 16;
        uint8_t type = e[4];
        if (type == 0x04 || type == 0x06 || type == 0x0E) {
            part_lba = rd32(e + 8);
            part_sectors = rd32(e + 12);
            break;
        }
    }
    if (!part_lba)
        return -1;

    if (disk_read(part_lba, 1, sector_buf) < 0)
        return -1;
    uint32_t bytes_per_sector = rd16(sector_buf + 11);
    uint32_t spc              = sector_buf[13];
    uint32_t reserved         = rd16(sector_buf + 14);
    uint32_t num_fats         = sector_buf[16];
    uint32_t root_entries     = rd16(sector_buf + 17);
    uint32_t total            = rd16(sector_buf + 19);
    uint32_t fat_size         = rd16(sector_buf + 22);
    if (!total)
        total = rd32(sector_buf + 32);

    if (rd16(sector_buf + 510) != 0xAA55 || bytes_per_sector != SECTOR_SIZE ||
        !spc || (spc & (spc - 1)) || !reserved || !num_fats || !fat_size)
        return -1;

    uint32_t root_sectors = (root_entries * 32 + SECTOR_SIZE - 1) / SECTOR_SIZE;
    uint32_t meta = reserved + num_fats * fat_size + root_sectors;
    if (total > part_sectors || total <= meta)
        return -1;

    /* The number of clusters is what tells FAT16 from FAT12 and FAT32,
     * whose tables look different. */
    uint32_t clusters = (total - meta) / spc;
    if (clusters < 4085 || clusters > 65524 || clusters + 2 > fat_size * 256)
        return -1;

    fs.sectors_per_cluster = spc;
    fs.num_fats = num_fats;
    fs.fat_sectors = fat_size;
    fs.fat_lba = part_lba + reserved;
    fs.root_lba = fs.fat_lba + num_fats * fat_size;
    fs.root_sectors = root_sectors;
    fs.data_lba = fs.root_lba + root_sectors;
    fs.max_cluster = clusters + 1;
    fs.next_free = 2;
    fs.mounted = 1;
    fat_buf_sector = dir_buf_lba = NO_SECTOR;
    fat_buf_changed = 0;
    free_state = COUNT;
    cwd_cluster = 0;
    cwd_path[0] = '/';
    cwd_path[1] = '\0';
    return 0;
}

static int mounted(void)
{
    if (!fs.mounted)
        console_puts("no filesystem mounted\n");
    return fs.mounted;
}

/* The same before a change. Without this, each step of it would complain
 * about something else. */
static int changeable(void)
{
    if (!mounted())
        return 0;
    if (!disk_writable())
        console_puts("the disk can only be read (is it write-protected?)\n");
    return disk_writable();
}

/* ---- FAT (cluster chain) access ------------------------------------- */

/* Cluster numbers come from the disk, so none is used without this. */
static int cluster_ok(uint32_t cluster)
{
    return cluster >= 2 && cluster <= fs.max_cluster;
}

static uint32_t cluster_bytes(void)
{
    return fs.sectors_per_cluster * SECTOR_SIZE;
}

static uint32_t cluster_lba(uint16_t cluster)
{
    return fs.data_lba + (uint32_t)(cluster - 2) * fs.sectors_per_cluster;
}

/* Write the changes in fat_buf to every copy of the FAT. */
static int fat_store(void)
{
    for (uint32_t f = 0; fat_buf_changed && f < fs.num_fats; f++)
        if (disk_write(fs.fat_lba + f * fs.fat_sectors + fat_buf_sector, 1,
                       fat_buf) < 0)
            return -1;
    fat_buf_changed = 0;
    return 0;
}

/* Have everything on the disk that was written so far. */
static int disk_sync(void)
{
    return fat_store() < 0 ? -1 : flush();
}

static int fat_load(uint16_t cluster)
{
    uint32_t sector = cluster / 256;
    if (fat_buf_sector == sector)
        return 0;
    if (fat_store() < 0)
        return -1;
    fat_buf_sector = NO_SECTOR;
    if (disk_read(fs.fat_lba + sector, 1, fat_buf) < 0)
        return -1;
    fat_buf_sector = sector;
    return 0;
}

/* The FAT entry of a cluster, or -1. */
static int fat_get(uint16_t cluster)
{
    if (!cluster_ok(cluster))
        return -1;
    if (table)
        return table[cluster];
    if (fat_load(cluster) < 0)
        return -1;
    return rd16(fat_buf + cluster % 256 * 2);
}

/* Whoever uses this has to call disk_sync, or after an error chain_free or
 * fat_forget, before anybody else gets a turn. */
static int fat_set(uint16_t cluster, uint16_t value)
{
    if (!cluster_ok(cluster) || fat_load(cluster) < 0)
        return -1;
    if (rd16(fat_buf + cluster % 256 * 2) == CLUSTER_FREE)
        free_clusters--;
    if (value == CLUSTER_FREE)
        free_clusters++;
    fat_buf[cluster % 256 * 2] = (uint8_t)value;
    fat_buf[cluster % 256 * 2 + 1] = (uint8_t)(value >> 8);
    fat_buf_changed = 1;
    if (table)
        table[cluster] = value;
    return 0;
}

/* The cluster after this one: 0 at the end of the chain, -1 if the chain
 * is damaged or unreadable. */
static int next_cluster(uint16_t cluster)
{
    int next = fat_get(cluster);
    if (next < 0)
        return -1;
    if (IS_EOC(next))
        return 0;
    return cluster_ok((uint32_t)next) ? next : -1;
}

static void count_free(void)
{
    uint32_t n = 0;
    for (uint32_t c = 2; c <= fs.max_cluster; c++) {
        int entry = fat_get((uint16_t)c);
        if (entry < 0) {        /* see dir_write for the next try */
            free_state = UNREADABLE;
            return;
        }
        n += entry == CLUSTER_FREE;
    }
    free_clusters = n;
    free_state = KNOWN;
}

void fat_space(uint32_t *total, uint32_t *left)
{
    *total = 0;
    *left = NO_NUMBER;
    if (!fs.mounted)
        return;
    if (free_state == COUNT)
        count_free();
    *total = (fs.max_cluster - 1) * fs.sectors_per_cluster / 2;
    if (free_state == KNOWN)
        *left = free_clusters * fs.sectors_per_cluster / 2;
}

uint32_t fat_changes(void)
{
    return changes;
}

/* Claim a free cluster as the end of a chain. 0 if there is none. */
static uint16_t cluster_alloc(void)
{
    for (uint32_t n = 2; n <= fs.max_cluster; n++) {
        uint16_t c = (uint16_t)fs.next_free;
        fs.next_free = c < fs.max_cluster ? c + 1u : 2;
        int entry = fat_get(c);
        if (entry < 0)
            return 0;
        if (entry == CLUSTER_FREE && !(table && marks[c]))
            return fat_set(c, CLUSTER_EOC) < 0 ? 0 : c;
    }
    return 0;                   /* disk full */
}

static void chain_free(uint16_t cluster)
{
    if (cluster)
        changes++;              /* there will be more room */
    /* Ends at any value that isn't a cluster. A chain that loops ends
     * too: its start is free by then. */
    while (cluster_ok(cluster)) {
        int next = fat_get(cluster);
        if (next < 0 || fat_set(cluster, CLUSTER_FREE) < 0)
            goto fail;
        cluster = (uint16_t)next;
    }
    if (!fat_buf_changed || disk_sync() == 0)
        return;
fail:
    fat_forget();
    console_puts("disk error: some space was not freed\n");
}

/* ---- directory iteration --------------------------------------------- */

static uint32_t entries_per_cluster(void)
{
    return fs.sectors_per_cluster * ENTRIES_PER_SECTOR;
}

/* Go to the next cluster of a directory. Returns 1, 0 if there is none, or
 * -1 on an error, which includes a chain that is too long or loops. */
static int dir_next_cluster(struct dir_iter *it)
{
    int next = next_cluster(it->cluster);
    if (next <= 0)
        return next;
    if ((it->visited + 1) * entries_per_cluster() >= DIR_MAX_ENTRIES)
        return -1;
    it->visited++;
    it->cluster = (uint16_t)next;
    it->sector = 0;
    return 1;
}

static void dir_begin(struct dir_iter *it, uint16_t dir_cluster)
{
    memset(it, 0, sizeof(*it));
    it->cluster = dir_cluster;
}

/* Advance to the next raw entry, filling *d and *where (the entry's disk
 * location). Returns 1, 0 past the last entry, or -1 on a read error. */
static int dir_next(struct dir_iter *it, struct dirent *d, struct loc *where)
{
    if (it->entry == ENTRIES_PER_SECTOR) {
        it->entry = 0;
        it->sector++;
    }
    if (it->cluster == 0) {
        if (it->sector >= fs.root_sectors)
            return 0;
    } else if (it->sector >= fs.sectors_per_cluster) {
        int r = dir_next_cluster(it);
        if (r <= 0)
            return r;
    } else if (!cluster_ok(it->cluster)) {
        return -1;
    }

    where->lba = it->sector + (it->cluster ? cluster_lba(it->cluster)
                                           : fs.root_lba);
    where->off = it->entry * 32;
    if (where->lba != dir_buf_lba) {
        dir_buf_lba = NO_SECTOR;
        if (disk_read(where->lba, 1, dir_buf) < 0) {
            unreadable = 1;
            return -1;
        }
        dir_buf_lba = where->lba;
    }
    memcpy(d, dir_buf + where->off, sizeof(*d));
    it->entry++;
    return 1;
}

/* Like dir_next, but only files and directories; 0 also at the end
 * marker. Puts the long name in long_name, with length 0 if there is none.
 * Doesn't fill in f->dir. */
static int dir_next_file(struct dir_iter *it, struct found *f)
{
    struct part_reader reader;

    f->parts = 0;
    parts_begin(&reader);
    for (;;) {
        f->pos = *it;
        int r = dir_next(it, &f->d, &f->at);
        if (r <= 0)
            return r;
        if (f->d.name[0] == 0x00)
            return 0;
        if (f->d.name[0] != DELETED &&
            (f->d.attr & ATTR_MASK) == ATTR_LFN) {
            if (!f->parts++)
                f->first = f->pos;
            parts_add(&reader, &f->d, &long_name);
        } else if (f->d.name[0] == DELETED || (f->d.attr & ATTR_VOLUME)) {
            f->parts = 0;
            parts_begin(&reader);
        } else {
            if (!f->parts)
                f->first = f->pos;
            parts_end(&reader, &f->d, &long_name);
            /* Only the root has no clusters, and only ".." leads there. */
            if ((f->d.attr & ATTR_DIR) && !f->d.cluster_lo &&
                f->d.name[0] != '.')
                f->d.cluster_lo = NOWHERE;
            return 1;
        }
    }
}

/* ---- names and paths -------------------------------------------------- */

static int same_entry(const struct found *a, const struct found *b)
{
    return a->at.lba == b->at.lba && a->at.off == b->at.off;
}

/*
 * How well does the file that dir_next_file has just found fit `wanted`?
 * SURELY: it is listed by that name. BY_CASE: only the case of letters
 * outside ASCII differs, so there may be another file that fits better.
 * BY_SHORT: that is its other, short name. 0 if it isn't meant.
 */
enum { BY_SHORT = 1, BY_CASE, SURELY };

static int fits(const struct found *f)
{
    char text[SHORT_SHOWN];
    int same = name_same(&wanted, &long_name);
    if (!same) {
        short_show(&f->d, text);
        same = name_same_text(&wanted, text);
        if (same && long_name.len)
            return BY_SHORT;
    }
    return same == SAME ? SURELY : same == ALIKE ? BY_CASE : 0;
}

/*
 * Look up `wanted` in a directory, passing over the entry `except` if that
 * is given. Returns 1 if found, with long_name set, 0 if not, or -1 if the
 * directory can't be read. Of several files the one that fits best counts,
 * whatever names another system may have given them.
 */
static int dir_find(uint16_t dir, const struct found *except,
                    struct found *f)
{
    /* "." and ".." don't exist as entries in the root directory. */
    if (dir == 0 && name_is_dots(&wanted)) {
        memset(f, 0, sizeof(*f));
        f->d.attr = ATTR_DIR;
        return 1;
    }

    struct dir_iter it, again;
    int r, best = 0;
    dir_begin(&it, dir);
    while ((r = dir_next_file(&it, f)) > 0) {
        if (except && same_entry(f, except))
            continue;
        int how = fits(f);
        if (how == SURELY)
            break;
        if (how > best) {
            best = how;
            again = f->first;
        }
    }
    if (r == 0 && best)
        r = dir_next_file(&again, f);
    f->dir = dir;
    return r;
}

/* Take the step to f, called `wanted`, in the text of a path: "" for the
 * root, or like "/docs". -1 if it gets longer than 255 characters. */
static int add_step(char *shown, const struct found *f)
{
    char text[NAME_LEN + 1];
    uint32_t n = strlen(shown);

    if (name_is_dots(&wanted)) {
        if (wanted.len == 2)
            while (n && shown[--n] != '/')
                ;
        shown[n] = '\0';
        return 0;
    }
    name_show(&long_name, &f->d, text);
    if (utf8_count(shown) + 1 + utf8_count(text) > NAME_LEN)
        return -1;
    shown[n] = '/';
    memcpy(shown + n + 1, text, strlen(text) + 1);
    return 0;
}

/*
 * Resolve a path to what is there, or with PARENT to the directory that
 * its last name is in, which is then in `wanted`. The root directory comes
 * as an entry with cluster 0 and at.lba 0. If shown isn't null, it follows
 * the path from the directory it names, with the names as they are listed.
 * 0 on success, or -1 and the reason in resolve_error.
 */
enum whole { WHOLE, PARENT };

static const char *resolve_error;
static const char read_error[] = "read error";

static int resolve(const char *path, enum whole whole, struct found *f,
                   char *shown)
{
    memset(f, 0, sizeof(*f));
    f->d.attr = ATTR_DIR;
    f->d.cluster_lo = *path == '/' ? 0 : cwd_cluster;
    resolve_error = "bad path";         /* as / has no last name */
    while (*path == '/')
        path++;

    while (*path) {
        uint32_t len = 0;
        while (path[len] && path[len] != '/')
            len++;
        int bad = name_set(&wanted, path, len);
        if (bad) {
            resolve_error = bad == NAME_TOO_LONG ? "name too long"
                                                 : "name is not in UTF-8";
            return -1;
        }
        path += len;
        while (*path == '/')
            path++;

        int found = 0;
        if (f->d.attr & ATTR_DIR) {     /* what came before this part */
            if (whole == PARENT && !*path)
                return 0;
            found = dir_find(f->d.cluster_lo, 0, f);
        }
        if (found <= 0) {
            resolve_error = found ? read_error
                : whole == PARENT ? "no such directory in the path"
                                  : "no such file or directory";
            return -1;
        }
        if (shown && add_step(shown, f) < 0) {
            resolve_error = "path too long";
            return -1;
        }
    }
    return whole == PARENT ? -1 : 0;
}

/* ---- read side --------------------------------------------------------- */

/* Resolve a directory, or say what is wrong with it. */
static int find_dir(const char *path, struct found *f, char *shown)
{
    if (!mounted())
        return -1;
    if (resolve(path, WHOLE, f, shown) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }
    if (!(f->d.attr & ATTR_DIR)) {
        kprintf("not a directory: %s\n", path);
        return -1;
    }
    return 0;
}

int fat_list(const char *path, uint32_t *pos, struct fat_entry *e)
{
    struct found f;
    if (find_dir(path, &f, 0) < 0)
        return -1;

    /* Go back to where the last call stopped. */
    struct dir_iter it;
    uint32_t in_cluster = *pos;
    int r = 1;
    dir_begin(&it, f.d.cluster_lo);
    if (it.cluster) {
        in_cluster %= entries_per_cluster();
        while (r > 0 && it.visited < *pos / entries_per_cluster())
            r = dir_next_cluster(&it);
    }
    it.sector = in_cluster / ENTRIES_PER_SECTOR;
    it.entry = in_cluster % ENTRIES_PER_SECTOR;

    if (r > 0)
        r = dir_next_file(&it, &f);
    if (r > 0) {
        *pos = it.visited * entries_per_cluster() +
               it.sector * ENTRIES_PER_SECTOR + it.entry;
        name_show(&long_name, &f.d, e->name);
        e->is_dir = (f.d.attr & ATTR_DIR) != 0;
        e->size = f.d.size;
        e->modified.year = 1980 + (f.d.mdate >> 9);
        e->modified.month = f.d.mdate >> 5 & 0x0F;
        e->modified.day = f.d.mdate & 0x1F;
        e->modified.hour = f.d.mtime >> 11;
        e->modified.minute = f.d.mtime >> 5 & 0x3F;
        e->modified.second = (f.d.mtime & 0x1F) * 2;
        e->start = cluster_ok(f.d.cluster_lo) ? f.d.cluster_lo : 0;
    } else if (r < 0) {
        console_puts("read error\n");
    }
    return r;
}

int fat_find_file(const char *path, uint32_t *size)
{
    struct found f;
    if (!fs.mounted)
        return 0;
    if (resolve(path, WHOLE, &f, 0) < 0)
        return resolve_error == read_error ? -1 : 0;
    *size = f.d.size;
    return !(f.d.attr & ATTR_DIR);
}

int fat_is_file(const char *path)
{
    uint32_t size;
    return fat_find_file(path, &size);
}

/*
 * Find how much of `size` bytes lies in one piece on the disk, in clusters
 * that follow each other. Returns the number of bytes and the cluster where
 * the next piece begins, or 0 if the chain is damaged or too short.
 */
static uint32_t chain_piece(uint16_t cluster, uint32_t size, uint16_t *next)
{
    uint32_t bytes = 0;
    for (*next = cluster; cluster_ok(cluster); cluster++) {
        bytes += cluster_bytes();
        if (bytes >= size)
            return size;
        int n = next_cluster(cluster);
        if (n <= 0)
            return 0;
        *next = (uint16_t)n;
        if (n != cluster + 1)
            return bytes;
    }
    return 0;
}

/* Read what begins with a cluster. Returns the one in which it ends, or 0 on
 * an error. */
static uint16_t chain_read(uint16_t cluster, uint8_t *dst, uint32_t size)
{
    uint16_t last = 0;
    while (size) {
        uint32_t lba = cluster_lba(cluster);
        last = cluster;
        uint32_t n = chain_piece(cluster, size, &cluster);
        uint32_t whole = n / SECTOR_SIZE, rest = n % SECTOR_SIZE;
        if (!n || disk_read(lba, whole, dst) < 0)
            return 0;
        if (rest) {
            if (disk_read(lba + whole, 1, sector_buf) < 0)
                return 0;
            memcpy(dst + whole * SECTOR_SIZE, sector_buf, rest);
        }
        last += (uint16_t)((n - 1) / cluster_bytes());
        dst += n;
        size -= n;
    }
    return last;
}

int fat_open(const char *path, struct fat_reader *r)
{
    struct found f;
    if (!mounted())
        return -1;
    if (resolve(path, WHOLE, &f, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }
    if (f.d.attr & ATTR_DIR) {
        kprintf("%s is a directory\n", path);
        return -1;
    }
    *r = (struct fat_reader){ .size = f.d.size, .first = f.d.cluster_lo,
                              .next = readers };
    readers = r;
    return 0;
}

int fat_read(struct fat_reader *r, void *to, uint32_t n)
{
    if (!n)
        return 0;
    /* Look only now where it goes on: that can have changed, see
     * fat_append. */
    int cluster = r->at ? next_cluster(r->at) : r->first;
    if (cluster <= 0 || !(r->at = chain_read((uint16_t)cluster, to, n))) {
        console_puts("read error\n");
        return -1;
    }
    r->pos += n;
    return 0;
}

/* Nothing points at this chain any more. Whoever still reads it frees it
 * later. */
static void chain_release(uint16_t first)
{
    int in_use = 0;
    for (struct fat_reader *r = readers; r; r = r->next)
        if (r->first == first)
            in_use = r->unnamed = 1;
    if (!in_use)
        chain_free(first);
}

void fat_close(struct fat_reader *r)
{
    for (struct fat_reader **p = &readers; *p; p = &(*p)->next) {
        if (*p == r) {
            *p = r->next;
            if (r->unnamed)
                chain_release(r->first);
            return;
        }
    }
}

void *fat_read_file(const char *path, uint32_t *size)
{
    struct fat_reader r;
    if (fat_open(path, &r) < 0)
        return 0;
    uint8_t *buf = kmalloc(r.size ? r.size : 1);
    if (!buf) {
        console_puts("out of memory\n");
    } else if (fat_read(&r, buf, r.size) < 0) {
        kfree(buf);
        buf = 0;
    }
    fat_close(&r);
    *size = r.size;
    return buf;
}

/* ---- write side --------------------------------------------------------- */

static int cluster_zero(uint16_t cluster)
{
    memset(sector_buf, 0, SECTOR_SIZE);
    for (uint32_t s = 0; s < fs.sectors_per_cluster; s++)
        if (data_write(cluster_lba(cluster) + s, 1, sector_buf) < 0)
            return -1;
    return 0;
}

/* Make a chain longer, for `size` more bytes. Returns the first new cluster,
 * or 0 if there isn't enough room or on an error. */
static uint16_t chain_grow(struct fat_writer *w, uint32_t size)
{
    uint16_t begin = 0;
    for (uint32_t done = 0; done < size; done += cluster_bytes()) {
        uint16_t c = cluster_alloc();
        if (!c || (w->last && fat_set(w->last, c) < 0)) {
            chain_free(c);
            return 0;
        }
        if (!begin)
            begin = c;
        w->last = c;
        if (!w->first)
            w->first = c;
    }
    return begin;
}

void fat_drop(struct fat_writer *w)
{
    chain_free(w->first);
    *w = (struct fat_writer){ 0 };
}

/* Write `size` more bytes, so that they are safely on the disk. What was
 * there before has to end with a whole cluster. On failure w is dropped. */
static int chain_write(struct fat_writer *w, const uint8_t *src,
                       uint32_t size)
{
    if (!size)
        return 0;
    uint16_t cluster = chain_grow(w, size);
    if (!cluster)
        goto fail;
    w->size += size;
    while (size) {
        /* Whole sectors straight from the data, the rest padded. */
        uint32_t lba = cluster_lba(cluster);
        uint32_t n = chain_piece(cluster, size, &cluster);
        uint32_t whole = n / SECTOR_SIZE, rest = n % SECTOR_SIZE;
        if (!n || data_write(lba, whole, src) < 0)
            goto fail;
        if (rest) {
            memset(sector_buf, 0, SECTOR_SIZE);
            memcpy(sector_buf, src + whole * SECTOR_SIZE, rest);
            if (data_write(lba + whole, 1, sector_buf) < 0)
                goto fail;
        }
        src += n;
        size -= n;
    }
    if (disk_sync() == 0)
        return 0;
fail:
    fat_drop(w);
    return -1;
}

int fat_write(struct fat_writer *w, const void *piece)
{
    return chain_write(w, piece, FAT_PIECE);
}

/* Let a chain go on with another cluster, or end if that is 0. */
static int chain_link(uint16_t from, uint16_t to)
{
    if (fat_set(from, to ? to : CLUSTER_EOC) == 0 && disk_sync() == 0)
        return 0;
    fat_forget();               /* it may be so now in one FAT or both */
    return -1;
}

/* ---- changing directories ----------------------------------------------- */

/*
 * What the sectors that a change has written so far held before, to go
 * back to if a later write fails. There are at most 5: one with a "..",
 * three for a new entry with its long name, and one with the old entry.
 */
#define MAX_SAVED 5

static struct {
    uint32_t lba;
    uint8_t data[SECTOR_SIZE];
} saved[MAX_SAVED];
static int nsaved;

/* Write sector_buf as one step of a change. */
static int change(uint32_t lba)
{
    if (nsaved == MAX_SAVED || disk_read(lba, 1, saved[nsaved].data) < 0)
        return -1;
    saved[nsaved++].lba = lba;
    return dir_write(lba, sector_buf);
}

/* Undo the change, the last step first. Returns 0 if all is as before. If
 * not, the steps before the one that is stuck stay, as they had to come
 * before it. */
static int undo(void)
{
    for (; nsaved; nsaved--) {
        uint32_t lba = saved[nsaved - 1].lba;
        const uint8_t *data = saved[nsaved - 1].data;
        if (dir_write(lba, data) == 0)
            continue;
        /* The write that failed may not have changed anything. But what is
         * read here can come from the drive's memory: it counts only once
         * the drive has written it. */
        if (disk_read(lba, 1, sector_buf) < 0 ||
            memcmp(sector_buf, data, SECTOR_SIZE) != 0 || flush() < 0)
            return -1;
    }
    return 0;
}

/* Rewrite an entry outside of any such change. */
static int loc_update(const struct loc *l, const struct dirent *d)
{
    if (disk_read(l->lba, 1, sector_buf) < 0)
        return -1;
    memcpy(sector_buf + l->off, d, sizeof(*d));
    return dir_write(l->lba, sector_buf);
}

/* Add an empty cluster to a directory; last is its last one so far. */
static int dir_grow(uint16_t last)
{
    uint16_t c = cluster_alloc();
    if (!c || cluster_zero(c) < 0 || disk_sync() < 0) {
        chain_free(c);
        console_puts("disk full or write error\n");
        return -1;
    }
    if (chain_link(last, c) < 0) {
        console_puts("write error\n");
        return -1;              /* may be linked in one FAT: don't free */
    }
    return 0;
}

/*
 * Find room for a number of entries in a row, extending a full directory.
 * The root has a fixed size and can't grow. Returns -1 with a message on
 * failure.
 */
static int find_slots(uint16_t dir, int need, struct dir_iter *start)
{
    struct dir_iter it;
    struct dirent d;
    struct loc l;
    int run = 0, ended = 0;     /* free slots so far; past the end marker */

    dir_begin(&it, dir);
    for (;;) {
        struct dir_iter here = it;
        int r = dir_next(&it, &d, &l);
        if (r < 0) {
            console_puts("read error\n");
            return -1;
        }
        if (r == 0) {
            if (run >= need)
                return 0;
            if (dir == 0 ||
                (it.visited + 1) * entries_per_cluster() >= DIR_MAX_ENTRIES) {
                console_puts("directory full\n");
                return -1;
            }
            if (dir_grow(it.cluster) < 0)
                return -1;
            continue;
        }

        if (d.name[0] == 0x00) {
            ended = 1;
        } else if (ended) {
            /* What follows the end marker can be anything. It must not
             * come to life when something is written over the marker, so
             * mark the end again, up to the slot after the new entries. */
            d.name[0] = 0x00;
            if (loc_update(&l, &d) < 0) {
                console_puts("write error\n");
                return -1;
            }
        }
        if (ended && run >= need)
            return 0;
        /* Parts of a long name are as good as free, unless a file comes
         * after them: a power cut has left them here. */
        if (!ended && d.name[0] != DELETED &&
            (d.attr & ATTR_MASK) != ATTR_LFN) {
            run = 0;
            continue;
        }
        if (!run++)
            *start = here;
        if (d.name[0] == DELETED && run >= need)
            return 0;
    }
}

/* In sector_buf, which holds a file's entry, delete that and as much of
 * its long name as is in the same sector. */
static void delete_here(const struct found *f)
{
    uint32_t before = (uint32_t)f->parts * 32;
    uint32_t off = before < f->at.off ? f->at.off - before : 0;
    for (; off <= f->at.off; off += 32)
        sector_buf[off] = DELETED;
}

/* The same on the disk, unless that is done already. */
static int delete_entry(const struct found *f)
{
    if (disk_read(f->at.lba, 1, sector_buf) < 0)
        return -1;
    if (sector_buf[f->at.off] == DELETED)
        return 0;
    delete_here(f);
    return change(f->at.lba);
}

/* Delete n entries that no file needs any more. */
static int tidy(struct dir_iter it, int n)
{
    struct dirent d;
    struct loc l;
    uint32_t lba = 0;           /* of what is in sector_buf */
    for (; n > 0; n--) {
        if (dir_next(&it, &d, &l) <= 0)
            goto fail;
        if (d.name[0] == DELETED)
            continue;
        if (l.lba != lba) {
            if ((lba && dir_write(lba, sector_buf) < 0) ||
                disk_read(l.lba, 1, sector_buf) < 0)
                goto fail;
            lba = l.lba;
        }
        sector_buf[l.off] = DELETED;
    }
    if (!lba || dir_write(lba, sector_buf) == 0)
        return 0;
fail:
    console_puts("disk error: some space was not freed\n");
    return -1;
}

/*
 * Write an entry, after the parts of its long name `wanted` (or 0). The
 * entry goes last, and the write that has it also deletes the entry `old`
 * that it replaces, if that is in the same sector.
 */
static int put_entry(struct dir_iter it, int parts, const struct dirent *d,
                     const struct found *old)
{
    struct loc l = { 0, 0 };
    for (int i = parts; i >= 0; i--) {
        struct dirent entry;
        uint32_t lba = l.lba;
        if (dir_next(&it, &entry, &l) <= 0)
            return -1;
        if (l.lba != lba) {
            if (lba && change(lba) < 0)
                return -1;
            if (disk_read(l.lba, 1, sector_buf) < 0)
                return -1;
            int last = l.off / 32 + (uint32_t)i < ENTRIES_PER_SECTOR;
            if (old && last && old->at.lba == l.lba)
                delete_here(old);
        }
        if (i)
            part_make(&wanted, i, d, &entry);
        else
            entry = *d;
        memcpy(sector_buf + l.off, &entry, sizeof(entry));
    }
    return change(l.lba);
}

/* Is there a file with this short name in a directory? -1 on an error. */
static int short_name_used(uint16_t dir, const struct dirent *d)
{
    struct dir_iter it;
    struct found f;
    int r;
    dir_begin(&it, dir);
    while ((r = dir_next_file(&it, &f)) > 0)
        if (memcmp(f.d.name, d->name, sizeof(d->name)) == 0)
            return 1;
    return r;
}

/* Give d a short name for `wanted` that no file in the directory has. */
static int find_alias(uint16_t dir, struct dirent *d)
{
    static uint8_t used[256];   /* one bit for each number from first on */
    const uint32_t many = sizeof(used) * 8;

    for (uint32_t first = 1; first + many <= MAX_ALIAS; first += many) {
        struct dir_iter it;
        struct found f;
        int r;
        memset(used, 0, sizeof(used));
        dir_begin(&it, dir);
        while ((r = dir_next_file(&it, &f)) > 0) {
            uint32_t n = alias_number(&f.d);
            if (n < first || n - first >= many)
                continue;
            alias_make(&wanted, n, d);
            if (memcmp(f.d.name, d->name, sizeof(d->name)) == 0)
                used[(n - first) / 8] |= (uint8_t)(1 << (n - first) % 8);
        }
        if (r < 0)
            return -1;
        for (uint32_t i = 0; i < many; i++) {
            if (!(used[i / 8] >> i % 8 & 1)) {
                alias_make(&wanted, first + i, d);
                return 0;
            }
        }
    }
    return -1;                  /* more files than fit in a directory */
}

/* Fill in the short name for a file `wanted`, which the directory doesn't
 * have yet. Returns how many parts the long one needs, or -1 on a read
 * error. */
static int make_short_name(uint16_t dir, struct dirent *d)
{
    int exact;
    if (short_from_name(&wanted, d, &exact))
        return exact ? 0 : parts_needed(&wanted);
    return find_alias(dir, d) < 0 ? -1 : parts_needed(&wanted);
}

/* Set the time of the last change, and for a new file that of its birth. */
static void set_time(struct dirent *d, int is_new)
{
    struct datetime t;
    rtc_read(&t);
    d->mdate = (uint16_t)((t.year - 1980) << 9 | t.month << 5 | t.day);
    d->mtime = (uint16_t)(t.hour << 11 | t.minute << 5 | t.second / 2);
    d->adate = d->mdate;
    if (is_new) {
        d->cdate = d->mdate;
        d->ctime = d->mtime;
        d->ctime_10ms = (uint8_t)(t.second % 2 * 100);
    }
}

/* ---- writing, removing, making directories ------------------------------- */

/* If name_ok says no to a new name. */
static const char bad_name[] =
    "a name can't contain \"*:<>?\\| or what can't be typed, "
    "or end in a dot or a space";

/* Find where a file or directory is, or would go: in dir, called `wanted`.
 * Returns whether it exists (filling *f if so), or -1 with a message. */
static int find_target(const char *path, struct found *dir, struct found *f)
{
    if (!changeable())
        return -1;
    if (resolve(path, PARENT, dir, 0) < 0 || name_is_dots(&wanted)) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }
    int exists = dir_find(dir->d.cluster_lo, 0, f);
    if (exists < 0) {
        console_puts("read error\n");
    } else if (!exists && !name_ok(&wanted)) {
        kprintf("%s: %s\n", bad_name, path);
        return -1;
    }
    return exists;
}

/* The same for a file that is to be written. */
static int find_writable(const char *path, struct found *dir,
                         struct found *f)
{
    int exists = find_target(path, dir, f);
    if (exists > 0 && (f->d.attr & (ATTR_DIR | ATTR_RDONLY))) {
        kprintf("%s is %s\n", path,
                f->d.attr & ATTR_DIR ? "a directory" : "read-only");
        return -1;
    }
    if (!exists && path[strlen(path) - 1] == '/') {
        kprintf("%s: there is no such directory\n", path);
        return -1;
    }
    return exists;
}

/* Prepare a new entry called `wanted`: its names and times, and a place
 * for it. Returns the parts of its long name, or -1 with a message. */
static int new_entry(uint16_t dir, struct dirent *d, struct dir_iter *pos)
{
    memset(d, 0, sizeof(*d));
    int parts = make_short_name(dir, d);
    if (parts < 0) {
        console_puts("read error\n");
        return -1;
    }
    set_time(d, 1);
    return find_slots(dir, parts + 1, pos) < 0 ? -1 : parts;
}

int fat_is_missing(const char *path)
{
    struct found dir, f;
    return fs.mounted && path[strlen(path) - 1] != '/' &&
           resolve(path, PARENT, &dir, 0) == 0 &&
           (dir.d.attr & ATTR_DIR) && name_ok(&wanted) &&
           dir_find(dir.d.cluster_lo, 0, &f) == 0;
}

int fat_check_write(const char *path)
{
    struct found dir, f;
    return find_writable(path, &dir, &f);
}

int fat_save(const char *path, struct fat_writer *w, const void *data,
             uint32_t size)
{
    struct found dir, f;
    int parts = 0;              /* an old file keeps its name */
    int exists = find_writable(path, &dir, &f);
    if (exists > 0)
        set_time(&f.d, 0);
    if (exists < 0 ||
        (!exists &&
         (parts = new_entry(dir.d.cluster_lo, &f.d, &f.pos)) < 0)) {
        fat_drop(w);
        return -1;
    }

    /* The old contents stay until the new ones are safely in place. */
    uint16_t old = f.d.cluster_lo;
    if (chain_write(w, data, size) < 0) {
        kprintf("disk full or write error: %s not saved\n", path);
        return -1;
    }
    f.d.cluster_lo = w->first;
    f.d.cluster_hi = 0;
    f.d.size = w->size;
    nsaved = 0;
    if (put_entry(f.pos, parts, &f.d, 0) < 0) {
        kprintf("write error: %s not saved\n", path);
        if (undo() == 0)        /* else the new data may be in use */
            fat_drop(w);
        return -1;
    }
    chain_release(old);
    return 0;
}

int fat_write_file(const char *path, const void *data, uint32_t size)
{
    struct fat_writer w = { 0 };
    return fat_save(path, &w, data, size);
}

int fat_tail(const char *path)
{
    struct found dir, f;
    int exists = find_writable(path, &dir, &f);
    return exists > 0 ? (int)(f.d.size % cluster_bytes()) : exists;
}

/* Copy the first n bytes of a cluster to one that is in use already behind
 * them. Returns what went wrong, or 0. */
static const char *copy_front(uint16_t from, uint16_t to, uint32_t n,
                              uint8_t *buf)
{
    uint32_t sectors = (n + SECTOR_SIZE - 1) / SECTOR_SIZE;
    if (disk_read(cluster_lba(to), sectors, buf) < 0 ||
        !chain_read(from, buf, n))
        return "read error";
    if (data_write(cluster_lba(to), sectors, buf) < 0 || disk_sync() < 0)
        return "write error";
    return 0;
}

/*
 * The full clusters of the old file stay where they are. The end of it is
 * copied to the front of the new ones, and they take the place of the cluster
 * that it was in. The entry doesn't tell of them yet: up to the size that it
 * has, the file is the same with them as before. Then one write of the entry
 * adds them. If there is no full cluster, that write leads to them as well.
 */
int fat_append(const char *path, struct fat_writer *w, void *data,
               uint32_t size)
{
    struct found dir, f;
    int exists = find_writable(path, &dir, &f);
    if (exists < 0) {           /* perhaps only for this moment */
        fat_drop(w);
        return -1;
    }
    if (!exists || !f.d.size)
        return exists && !size ? 0 : fat_save(path, w, data, size);
    uint32_t tail = f.d.size % cluster_bytes();
    uint32_t added = w->size + size - tail;
    if (!added)
        return 0;

    /* The last full cluster, and what comes behind it so far, if anything. */
    uint32_t full = f.d.size / cluster_bytes();
    int before = 0, old = full < fs.max_cluster ? f.d.cluster_lo : -1;
    for (; old > 0 && full; full--) {
        before = old;
        old = next_cluster((uint16_t)before);
    }

    /* What hasn't been written yet can get its front here. */
    int early = w->first != 0;
    const char *problem = "read error";
    if (old >= 0 && !full && f.d.size <= 0xFFFFFFFF - added &&
        (early || !tail || chain_read((uint16_t)old, data, tail))) {
        problem = "disk full or write error";
        if (chain_write(w, data, size) == 0)
            problem = early && tail
                ? copy_front((uint16_t)old, w->first, tail, data) : 0;
    }
    if (problem) {
        kprintf("%s: %s not saved\n", problem, path);
        fat_drop(w);
        return -1;
    }

    int undone = 1;
    nsaved = 0;
    f.d.size += added;
    if (!before)
        f.d.cluster_lo = w->first;
    set_time(&f.d, 0);
    if (!before || chain_link((uint16_t)before, w->first) == 0) {
        if (put_entry(f.pos, 0, &f.d, 0) == 0) {
            chain_release((uint16_t)old);
            return 0;
        }
        undone = undo() == 0;
    }
    /* What isn't certainly undone may be in use now. */
    if (undone && (!before ||
                   chain_link((uint16_t)before, (uint16_t)old) == 0))
        fat_drop(w);
    kprintf("write error: %s not saved\n", path);
    return -1;
}

/* 1 if a directory has no entries but "." and "..", 0 if it has, -1 if it
 * can't be read. */
static int dir_empty(uint16_t cluster)
{
    struct dir_iter it;
    struct found f;
    int r;
    dir_begin(&it, cluster);
    while ((r = dir_next_file(&it, &f)) > 0)
        if (f.d.name[0] != '.')
            return 0;
    return r < 0 ? -1 : 1;
}

int fat_rm(const char *path, int read_only_too)
{
    struct found f;
    if (!changeable())
        return -1;
    if (resolve(path, WHOLE, &f, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }

    const char *problem = 0;
    if (f.at.lba == 0 || f.d.name[0] == '.')
        problem = "not a removable name";
    else if ((f.d.attr & ATTR_RDONLY) && !read_only_too)
        problem = "read-only";
    else if (f.d.attr & ATTR_DIR) {
        int empty = cluster_ok(f.d.cluster_lo) ? dir_empty(f.d.cluster_lo)
                                               : 1;     /* it has nothing */
        if (f.d.cluster_lo == cwd_cluster)
            problem = "current directory";
        else if (empty <= 0)
            problem = empty < 0 ? "read error" : "directory not empty";
        for (struct fat_hold *h = holds; h && !problem; h = h->next)
            if (h->dir == f.d.cluster_lo)
                problem = h->why;
    }
    if (problem) {
        kprintf("cannot remove %s: %s\n", path, problem);
        return -1;
    }

    nsaved = 0;
    if (delete_entry(&f) < 0) {
        undo();
        console_puts("write error\n");
        return -1;
    }
    chain_release(f.d.cluster_lo);
    tidy(f.first, f.parts);     /* a long name may have begun further ahead */
    return 0;
}

int fat_mkdir(const char *path)
{
    struct found dir, f;
    int exists = find_target(path, &dir, &f);
    if (exists < 0)
        return -1;
    if (exists) {
        kprintf("already exists: %s\n", path);
        return -1;
    }
    int parts = new_entry(dir.d.cluster_lo, &f.d, &f.pos);
    if (parts < 0)
        return -1;

    uint16_t c = cluster_alloc();
    if (!c || cluster_zero(c) < 0)
        goto fail;
    f.d.attr = ATTR_DIR;
    f.d.cluster_lo = c;

    /* "." and ".." entries in the new directory's first sector. */
    struct dirent dots[2] = { f.d, f.d };
    for (int i = 0; i < 2; i++) {
        memset(dots[i].name, ' ', sizeof(dots[i].name));
        dots[i].small = 0;
    }
    dots[0].name[0] = dots[1].name[0] = dots[1].name[1] = '.';
    dots[1].cluster_lo = dir.d.cluster_lo;
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, dots, sizeof(dots));
    if (data_write(cluster_lba(c), 1, sector_buf) < 0 || disk_sync() < 0)
        goto fail;

    nsaved = 0;
    if (put_entry(f.pos, parts, &f.d, 0) == 0)
        return 0;
    if (undo() < 0)
        c = 0;                  /* the entry may be on the disk: don't free */

fail:
    chain_free(c);
    console_puts("disk full or write error\n");
    return -1;
}

/* ---- renaming ------------------------------------------------------------ */

/* "." or "..". */
static int is_dots(const struct dirent *d)
{
    return memcmp(d->name, "..         ", sizeof(d->name)) == 0 ||
           memcmp(d->name, ".          ", sizeof(d->name)) == 0;
}

/* The ".." of a directory, which is always its second entry. -1 if this is
 * none, or if it can't be read: it begins with a ".", which leads to itself. */
static int find_parent(uint16_t dir, struct dirent *d, struct loc *l)
{
    struct dir_iter it;
    dir_begin(&it, dir);
    if (dir_next(&it, d, l) <= 0 || !is_dots(d) || d->name[1] == '.' ||
        d->cluster_lo != dir ||
        dir_next(&it, d, l) <= 0 || !is_dots(d) || d->name[1] != '.')
        return -1;
    return 0;
}

static int set_parent(uint16_t dir, uint16_t parent)
{
    struct dirent d;
    struct loc l;
    if (find_parent(dir, &d, &l) < 0 || disk_read(l.lba, 1, sector_buf) < 0)
        return -1;
    d.cluster_lo = parent;
    memcpy(sector_buf + l.off, &d, sizeof(d));
    return change(l.lba);
}

/* Go from a directory to the one that it is in, and get its entry there. -1 if
 * that can't be read, or if its ".." is wrong: trusting that, a directory could
 * be moved into itself and be lost. */
static int dir_up(uint16_t *dir, struct found *f)
{
    struct dir_iter it;
    struct dirent up;
    struct loc l;
    if (find_parent(*dir, &up, &l) < 0)
        return -1;
    dir_begin(&it, up.cluster_lo);
    while (dir_next_file(&it, f) > 0) {
        if ((f->d.attr & ATTR_DIR) && f->d.cluster_lo == *dir &&
            !is_dots(&f->d)) {
            *dir = f->dir = up.cluster_lo;
            return 0;
        }
    }
    return -1;
}

/* Is a directory the same as another, or anywhere inside it? -1 if the way
 * up from it isn't clear. */
static int is_inside(uint16_t dir, uint16_t other)
{
    /* No path leads deeper than this: cwd_path and one more line. */
    for (int depth = 0; depth < 256; depth++) {
        struct found f;
        if (dir == other)
            return 1;
        if (dir == 0)
            return 0;
        if (dir_up(&dir, &f) < 0)
            return -1;
    }
    return -1;
}

/* Are two entries names of one file? Empty files have no clusters. */
static int same_file(const struct found *a, const struct found *b)
{
    return a->d.cluster_lo == b->d.cluster_lo &&
           (a->d.cluster_lo ||
            memcmp(a->d.name, b->d.name, sizeof(a->d.name)) == 0);
}

/* What speaks against moving src to dir, where dst exists or not? */
static const char *move_problem(const struct found *src,
                                const struct found *dir, int exists,
                                const struct found *dst, int replace)
{
    static const char is_file[] = "there is a file of that name";

    if (src->d.attr & ATTR_RDONLY)
        return "read-only";
    if (exists < 0)
        return read_error;
    if (exists && (dst->d.attr & ATTR_RDONLY))
        return "the file there is read-only";

    if (src->d.attr & ATTR_DIR) {
        int cwd_in_it = is_inside(cwd_cluster, src->d.cluster_lo);
        int into_itself = is_inside(dir->d.cluster_lo, src->d.cluster_lo);
        if (cwd_in_it < 0 || into_itself < 0)
            return "damaged or unreadable directory";
        if (cwd_in_it)
            return "the current directory is in it";
        for (struct fat_hold *h = holds; h; h = h->next) {
            int in_it = is_inside(h->dir, src->d.cluster_lo);
            if (in_it)
                return in_it < 0 ? "damaged or unreadable directory" : h->why;
        }
        if (into_itself)
            return "the new place is inside it";
        if (exists && !(dst->d.attr & ATTR_DIR))
            return is_file;
    }
    /* Two names for one directory are left from a mv that was cut short. */
    if (exists && (dst->d.attr & ATTR_DIR) &&
        dst->d.cluster_lo != src->d.cluster_lo)
        return "there is a directory of that name";
    /* And so are two for one file, but empty ones can't be told apart. */
    if (exists && !replace && (!src->d.cluster_lo ||
                               dst->d.cluster_lo != src->d.cluster_lo))
        return is_file;
    return 0;
}

/*
 * Prepare the entry d, so far a copy of src's, for a directory that has no
 * file `wanted` yet: find its short name, unless both names are to stay,
 * and a place, pos. Returns the parts of its long name, or -1 with a
 * message. *left is how many of src's old entries are to be deleted then.
 */
static int renamed_entry(const struct found *src, uint16_t dir, int parts,
                         struct dirent *d, struct dir_iter *pos, int *left)
{
    int used = 0;
    if (parts < 0)
        parts = make_short_name(dir, d);
    else if (parts > 0)
        used = short_name_used(dir, d);
    if (parts < 0 || used < 0 || (used && find_alias(dir, d) < 0)) {
        console_puts("read error\n");
        return -1;
    }

    *left = src->parts + 1;
    if (src->dir != dir || parts > src->parts)
        return find_slots(dir, parts + 1, pos) < 0 ? -1 : parts;

    /* The new name fits in the place of the old one. */
    *left = src->parts - parts;
    *pos = src->first;
    for (int i = 0; i < *left; i++) {
        struct dirent unused;
        struct loc l;
        if (dir_next(pos, &unused, &l) <= 0) {
            console_puts("read error\n");
            return -1;
        }
    }
    return parts;
}

/* What the file is called that dir_next_file has just found. */
static void get_name(const struct dirent *d, struct name *n)
{
    char text[SHORT_SHOWN];
    *n = long_name;
    if (!n->len) {
        short_show(d, text);
        name_set(n, text, strlen(text));
    }
}

int fat_rename(const char *from, const char *to, int replace)
{
    static struct name own;     /* what the file is called so far */
    struct found src, dir, dst;

    if (!changeable())
        return -1;
    if (resolve(from, WHOLE, &src, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, from);
        return -1;
    }
    if (src.at.lba == 0 || src.d.name[0] == '.') {
        kprintf("cannot move %s: not a movable name\n", from);
        return -1;
    }
    int own_parts = parts_needed(&long_name);
    get_name(&src.d, &own);

    /* Into a directory it goes under the name it has. But if `to` is just
     * another name of the directory being moved, that's not what is meant. */
    int found = resolve(to, WHOLE, &dir, 0);
    int into = found == 0 && (dir.d.attr & ATTR_DIR) &&
               !((src.d.attr & ATTR_DIR) && dir.d.name[0] != '.' &&
                 dir.d.cluster_lo == src.d.cluster_lo);
    if (into) {
        wanted = own;
    } else if ((found < 0 && resolve_error == read_error) ||
               resolve(to, PARENT, &dir, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, to);
        return -1;
    }

    int exists = dir_find(dir.d.cluster_lo, &src, &dst);

    /* If src only gets its name in another case, a second one like it can
     * be left from a mv that was cut short. Any other file that was found
     * is one with this as its short name, on an odd disk: leave it alone.
     * But if it is what the new name means exactly, and src's old one was
     * just like it but for the case, it is replaced as always. */
    int same_dir = src.dir == dir.d.cluster_lo;
    int same_name = same_dir ? name_same(&wanted, &own) : 0;
    if (exists > 0 && same_name && !same_file(&src, &dst) &&
        (same_name == SAME || fits(&dst) != SURELY))
        exists = 0;
    if (!exists && !into && !name_ok(&wanted)) {
        kprintf("%s: %s\n", bad_name, to);
        return -1;
    }
    const char *problem = move_problem(&src, &dir, exists, &dst, replace);
    if (!problem && !into && !(src.d.attr & ATTR_DIR) &&
        to[strlen(to) - 1] == '/')
        problem = "there is no such directory";
    if (problem) {
        kprintf("cannot move %s: %s\n", from, problem);
        return -1;
    }

    if (same_name &&
        memcmp(wanted.text, own.text, (uint32_t)own.len * 2) == 0) {
        if (!exists)
            return 0;           /* that is what it's called */
        struct found other = dst;
        dst = src;              /* it is here twice: keep the new name */
        src = other;
    }

    struct dirent d = src.d;
    int parts = 0, left = src.parts + 1;
    if (exists) {               /* what is there keeps its name */
        memcpy(d.name, dst.d.name, sizeof(d.name));
        d.small = dst.d.small;
    } else {
        parts = renamed_entry(&src, dir.d.cluster_lo, into ? own_parts : -1,
                              &d, &dst.pos, &left);
        if (parts < 0)
            return -1;
    }

    /* First the new entry, then the old one goes, unless put_entry could do
     * both at once. An error in between takes back the new one. */
    nsaved = 0;
    if (((d.attr & ATTR_DIR) && !same_dir &&
         set_parent(d.cluster_lo, dir.d.cluster_lo) < 0) ||
        put_entry(dst.pos, parts, &d, &src) < 0 ||
        (left > src.parts && delete_entry(&src) < 0)) {
        if (undo() == 0)
            kprintf("disk error: %s not moved\n", from);
        else
            kprintf("disk error: %s may be half moved, "
                    "look with ls and repeat it\n", from);
        return -1;
    }
    if (exists && dst.d.cluster_lo != d.cluster_lo)
        chain_release(dst.d.cluster_lo);
    /* The long name still counts if none of it is gone, which can be if all
     * of it is in the sector before, and the short one is the same. */
    if (tidy(src.first, left) < 0 && left == src.parts && !src.at.off &&
        memcmp(d.name, src.d.name, sizeof(d.name)) == 0) {
        kprintf("disk error: %s may be half moved, "
                "look with ls and repeat it\n", from);
        return -1;
    }
    return 0;
}

/* ---- the check at the start ---------------------------------------------- */

/*
 * At the start, when nobody uses the disk yet, all that has a name is looked
 * at, and what belongs to it. Then
 *
 *  - what a power cut has left is put right, see the beginning of this file: a
 *    file or directory with two names loses one, ".." leads to where it is, the
 *    second FAT is made like the first, and room that nothing leads to is free
 *    again;
 *  - what else is damaged is told by name. A file ends where its own good part
 *    ends, and one that shares clusters with another gets its own, with the
 *    same in them, so that it can be changed or removed without harm to others.
 *    What nothing leads to may be a part of something then, and gets a name.
 *
 * Nothing that could be read before is gone or different afterwards. If
 * anything can't be read, nothing is changed. And whenever the power fails
 * here, the next start finds the same again, or less.
 */

/* What `marks` says of a cluster. */
enum {
    OWNED  = 0x01,              /* something with a name has it, */
    SHARED = 0x02,              /* and something else as well */
    FOLDER = 0x04,              /* a directory begins here, */
    TODO   = 0x08,              /* which hasn't been looked through yet, */
    TODO_2 = 0x10,              /* or not by drop_name */
    MINE   = 0x20,              /* it is in the chain that is being followed */
    FINE   = 0x40,              /* with the FAT that is in `table`, what begins
                                 * here is whole, or a directory goes on here
                                 * with more names, */
    FINE_2 = 0x80,              /* or with the other one */
};

/* If more than this is damaged, it was no small accident. Perhaps not even
 * what is believed here about the disk is true: then leave it alone. */
#define A_FEW 8

static int damaged, odd;        /* how much is, and how much isn't as it should
                                 * be at all */
static const uint16_t *second;  /* the other FAT, while both are compared, */
static int worse;               /* and is anything less whole with that? */
#define NAMED 3                 /* so many are told by name, */
static int told;                /* of so many, */
static uint16_t last_told = NOWHERE;    /* the last directory with NONSENSE */

/* What there is to say. The worst comes first, but is only known at the end:
 * there is room for it in front. */
static const char hopeless[] =
    "Something is wrong with the disk: copy what you need to another one.\n";
#define IN_FRONT (sizeof(hopeless) - 1)
static char report[IN_FRONT + NAMED * 400 + 500];
static uint32_t report_end;

static void add_to_report(char c, void *arg)
{
    (void)arg;
    if (report_end < sizeof(report) - 1)
        report[report_end++] = c;
}

static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vformat(add_to_report, 0, fmt, ap);
    va_end(ap);
}

int fat_report(char *text, uint32_t n)
{
    const char *from = report + (*report ? 0 : IN_FRONT);
    uint32_t length = strlen(from);
    if (length >= n)
        length = n - 1;
    memcpy(text, from, length);
    text[length] = '\0';
    report[0] = report[IN_FRONT] = '\0';
    return (int)length;
}

/* A chain up to where it ends, makes no sense or comes round again. */
struct chain {
    uint16_t last;              /* its last cluster, or 0 if it has none, */
    uint16_t end;               /* and what the FAT says there */
    uint32_t room;              /* in bytes */
    uint8_t marks;              /* of any of its clusters */
};

/* With `take`, they belong to somebody now. */
static struct chain follow(uint16_t first, int take)
{
    struct chain c = { .end = first };
    while (cluster_ok(c.end) && !(marks[c.end] & MINE)) {
        c.last = c.end;
        c.end = table[c.last];
        c.room += cluster_bytes();
        c.marks |= marks[c.last];
        marks[c.last] |= MINE;
    }
    for (uint16_t at = first; cluster_ok(at) && (marks[at] & MINE);
         at = table[at]) {
        marks[at] ^= MINE;
        if (take)
            marks[at] |= marks[at] & OWNED ? SHARED : OWNED;
    }
    return c;
}

/* Goes through the root and all directories that are marked as FOLDER, and
 * those that get that mark meanwhile. */
struct walk {
    struct dir_iter it;
    uint16_t dir;
    uint8_t todo;
};

static void walk_begin(struct walk *w, uint8_t todo)
{
    w->todo = todo;
    w->dir = 0;
    dir_begin(&w->it, 0);
    for (uint32_t c = 2; c <= fs.max_cluster; c++)
        if (marks[c] & FOLDER)
            marks[c] |= todo;
}

/* The next file or directory. 0 after the last, or if something can't be
 * read. If the chain of a directory is damaged, it goes on with others. */
static int walk_next(struct walk *w, struct found *f)
{
    for (;;) {
        while (dir_next_file(&w->it, f) > 0) {
            f->dir = w->dir;
            if (!w->dir || !is_dots(&f->d) || f->at.off >= 64 ||
                f->at.lba != cluster_lba(w->dir))       /* they come first */
                return 1;
        }
        uint32_t n = 1;
        for (; n < fs.max_cluster && !(marks[w->dir] & w->todo); n++)
            w->dir = w->dir < fs.max_cluster ? w->dir + 1 : 2;
        if (unreadable || n == fs.max_cluster)
            return 0;
        marks[w->dir] ^= w->todo;
        dir_begin(&w->it, w->dir);
    }
}

/* What can be wrong with a file or directory. */
enum {
    NONSENSE = 1,               /* that isn't an entry at all */
    BROKEN = 2,                 /* some of it is missing */
    DOUBLE = 4,                 /* it shares clusters with another */
    DAMAGE = NONSENSE | BROKEN | DOUBLE,
    ASTRAY = 8,                 /* its ".." leads to another place */
    MASKED = 32,                /* it is a directory, but not by its entry */
    LOOSE = 16,                 /* it is whole, but its chain doesn't end */
};

static int is_nonsense(const struct dirent *d)
{
    for (uint32_t i = 0; i < sizeof(d->name); i++)
        if (d->name[i] < ' ' && (i || d->name[0] != 0x05))
            return 1;
    return (d->attr & ~ATTR_MASK) || is_dots(d);
}

/* Follows its chain as well, and with `take` its clusters are its own. */
static int examine(const struct found *f, struct chain *c, int take)
{
    const struct dirent *d = &f->d;
    struct dirent up;
    struct loc l;
    uint16_t first = d->cluster_lo;
    int wrong = 0;

    if (is_nonsense(d)) {
        /* If all else fits, only the name is damaged. */
        *c = follow(first, 0);
        if (take && IS_EOC(c->end) && !(c->marks & OWNED) &&
            d->size <= c->room && d->size + cluster_bytes() > c->room)
            follow(first, 1);
        return NONSENSE;
    }
    *c = (struct chain){ 0 };
    if (!first && !d->size)
        return 0;

    *c = follow(first, take);
    if (c->marks & (take ? OWNED : SHARED))
        wrong = DOUBLE;
    int loose = !c->last || !IS_EOC(c->end);
    if (!(d->attr & ATTR_DIR)) {
        if (!d->size && c->end != CLUSTER_FREE &&
            find_parent(first, &up, &l) == 0)
            wrong |= MASKED;
        return wrong | (d->size > c->room ? BROKEN : loose ? LOOSE : 0);
    }
    if (take && c->last && !(marks[first] & FOLDER))
        marks[first] |= FOLDER | TODO;
    if (find_parent(first, &up, &l) < 0)
        return wrong | BROKEN;
    if (loose || c->room > DIR_MAX_ENTRIES * 32)
        wrong |= BROKEN;
    return wrong | (up.cluster_lo != f->dir ? ASTRAY : 0);
}

/* May the entries of this directory be believed and changed? Not if it can be
 * something else, to which a wrong number leads. */
static int is_sure(uint16_t dir)
{
    struct dirent up;
    struct loc l;
    return !dir || find_parent(dir, &up, &l) == 0;
}

/* A directory can also go on in a file. What looks like an entry in this part
 * is the file's then, and stays as it is until that has its own copy. But it
 * can be a file, beginning at `first`, that goes on in the directory. */
static int is_in_a_file(uint16_t here, uint16_t first)
{
    if (!(marks[here] & SHARED))
        return 0;
    for (uint32_t n = 0; cluster_ok(first) && n < fs.max_cluster; n++) {
        if (first == here)
            return 0;
        first = table[first];
    }
    return 1;
}

/* Is this file whole with the second FAT as well? If it is `sure` that it is
 * with the first, it has to be the same. */
static int is_same_there(const struct dirent *d, int sure)
{
    uint16_t at = d->cluster_lo;
    if (!cluster_ok(at))
        return 1;               /* it is empty */
    /* (The entry of a directory can say any size.) */
    for (uint32_t n = cluster_bytes(); sure && n < d->size && cluster_ok(at);
         n += cluster_bytes()) {
        if (second[at] != table[at])
            return 0;
        at = table[at];
    }
    return marks[d->cluster_lo] & FINE_2;
}

/* The path of an entry, or as much of its end as can be found and fits. */
static const char *path_of(const struct found *f)
{
    static char text[NAME_LEN + 1], name[NAME_LEN + 1];
    struct found at = *f;
    uint16_t dir = f->dir;
    char *p = text + sizeof(text) - 1;
    do {
        struct dir_iter again = at.first;
        if (dir_next_file(&again, &at) <= 0)
            break;
        name_show(&long_name, &at.d, name);
        uint32_t n = strlen(name);
        if (n + 1 > (uint32_t)(p - text))
            break;
        p -= n;
        memcpy(p, name, n);
        *--p = '/';
    } while (dir && dir_up(&dir, &at) == 0);
    return p;
}

static const char *path_of_dir(uint16_t dir)
{
    struct found f;
    return dir && dir_up(&dir, &f) == 0 ? path_of(&f) : "/";
}

static void tell(const struct found *f, const struct chain *c, int wrong)
{
    int nonsense = wrong & NONSENSE;
    if (nonsense && last_told == f->dir)
        return;
    if (nonsense)
        last_told = f->dir;
    if (++told > NAMED)
        return;
    if (nonsense || (f->d.attr & ATTR_DIR))
        say("the folder %s is damaged\n",
            nonsense ? path_of_dir(f->dir) : path_of(f));
    else
        say("%s is damaged%s\n", path_of(f),
            wrong & DOUBLE ? ": a part of it may be from another file" :
            c->last ? ", and only its beginning is left" :
                      ", and nothing of it is left");
}

/* A file or directory may have two names, as a move leaves them that was cut
 * short: all but the names is the same. Take one of them away: that in the
 * trash, or that where the ".." of a directory doesn't lead. Returns whether
 * there were two. */
static int drop_name(const struct found *f)
{
    struct found twin, trash, found;
    const struct found *gone = f, *stays = &twin;
    struct walk w;
    struct dirent up;
    struct loc l;
    walk_begin(&w, TODO_2);
    do {
        if (!walk_next(&w, &twin))
            return 0;
    } while (same_entry(f, &twin) || f->d.attr != twin.d.attr ||
             memcmp(&f->d.ctime_10ms, &twin.d.ctime_10ms, 19) != 0 ||
             !is_sure(twin.dir) || is_in_a_file(w.it.cluster, 0));

    name_set(&wanted, "Trash", 5);
    int is_dir = f->d.attr & ATTR_DIR, in_trash = 0;
    if (dir_find(0, 0, &trash) > 0)
        in_trash = (is_inside(f->dir, trash.d.cluster_lo) > 0) -
                   (is_inside(twin.dir, trash.d.cluster_lo) > 0);
    if (in_trash < 0 ||
        (!in_trash && !(is_dir && find_parent(f->d.cluster_lo, &up, &l) == 0 &&
                        up.cluster_lo == twin.dir))) {
        gone = &twin;
        stays = f;
    }
    /* Does the name that stays lead there from the root? If more is wrong,
     * another file can have the same name and come first, or the directory is
     * somewhere inside itself. */
    w.it = stays->first;
    dir_next_file(&w.it, &found);
    get_name(&found.d, &wanted);
    if (dir_find(stays->dir, 0, &found) <= 0 || !same_entry(&found, stays) ||
        is_inside(stays->dir, f->d.cluster_lo) != 0 || delete_entry(gone) < 0)
        return 0;
    tidy(gone->first, gone->parts);
    if (++told <= NAMED)
        say("%s was in two places, and is in one again\n", path_of(stays));
    return 1;
}

/* Let a file end where its own good part ends. The entry comes first: with the
 * new size it fits to both FATs, if the power fails between them. */
static int cut(struct found *f, const struct chain *c)
{
    /* (If it is empty, it can be a cluster that it never had.) */
    if (!c->last ||
        (!f->d.size && table[f->d.cluster_lo] == CLUSTER_FREE))
        f->d.cluster_lo = 0;
    if (f->d.size > c->room)
        f->d.size = c->room;
    return loc_update(&f->at, &f->d) == 0 &&
           (!f->d.cluster_lo || IS_EOC(c->end) || chain_link(c->last, 0) == 0);
}

/* Give a file clusters of its own, with the same in them. */
static int copy(struct found *f, uint32_t size)
{
    struct fat_reader r = { .first = f->d.cluster_lo };
    struct fat_writer w = { 0 };
    uint8_t *piece = kmalloc(FAT_PIECE);
    int rc = piece ? 0 : -1;
    while (rc == 0 && r.pos < size) {
        uint32_t n = size - r.pos < FAT_PIECE ? size - r.pos : FAT_PIECE;
        rc = fat_read(&r, piece, n);
        if (rc == 0)
            rc = chain_write(&w, piece, n);
    }
    kfree(piece);
    if (rc < 0) {
        fat_drop(&w);
        return 0;
    }
    f->d.cluster_lo = w.first;
    f->d.size = size;
    return loc_update(&f->at, &f->d) == 0;
}

enum job { LOOK, NAMES, TELL, MEND };

/* Go through all that has a name, and do this with it. Returns whether
 * anything on the disk is different now. */
static int go_through(enum job what, uint8_t fine)
{
    struct walk w;
    struct found f;
    struct chain c;
    const char *path = 0;
    int done = 0, patience = 20;        /* looking for a name takes long */
    if (what == LOOK) {
        damaged = odd = worse = 0;
        for (uint32_t i = 0; i <= fs.max_cluster; i++)
            marks[i] &= (FINE | FINE_2) & (uint8_t)~fine;
    }
    walk_begin(&w, TODO);
    while (walk_next(&w, &f)) {
        int wrong = examine(&f, &c, what == LOOK);
        uint16_t first = f.d.cluster_lo;
        uint16_t here = w.it.cluster;   /* the part of the directory with it */
        int sure = !(wrong & (DOUBLE | LOOSE));
        nsaved = 0;
        if (unreadable) {
            path = path_of(&f);
            break;
        }
        if (what == LOOK && c.last && !(wrong & DAMAGE))
            marks[first] |= fine;
        if (what == LOOK && !(wrong & NONSENSE) && here != w.dir)
            marks[here] |= fine;
        if (second && !(wrong & NONSENSE) &&
            ((here != w.dir && !(marks[here] & FINE_2)) ||
             (!(wrong & BROKEN) && !is_same_there(&f.d, sure))))
            worse = 1;
        if (!wrong || !is_sure(f.dir))
            continue;           /* of such a directory only itself counts */
        if (what == LOOK) {
            damaged += (wrong & DAMAGE) != 0;
            odd++;
        } else if (what == TELL) {
            if (wrong & DAMAGE)
                tell(&f, &c, wrong);
        } else if ((wrong & NONSENSE) || is_in_a_file(here, first)) {
            continue;
        } else if (what == NAMES) {
            if (wrong & DAMAGE) {
                if ((wrong & DOUBLE) && (marks[first] & SHARED) &&
                    patience-- > 0)
                    done |= drop_name(&f);
            } else if (wrong & MASKED) {
                f.d.attr |= ATTR_DIR;
                done |= loc_update(&f.at, &f.d) == 0;
            } else if (wrong & LOOSE) {
                done |= cut(&f, &c);
            } else {
                done |= set_parent(first, f.dir) == 0;
            }
        } else {
            /* A directory can have been removed under its other name. Then it
             * was empty, and its cluster is as it was. */
            if (f.d.attr & ATTR_DIR)
                done = c.last == first && c.end == CLUSTER_FREE &&
                       chain_link(first, 0) == 0;
            else
                done = wrong & DOUBLE
                     ? copy(&f, f.d.size < c.room ? f.d.size : c.room)
                     : cut(&f, &c);
            if (done)
                break;          /* the marks aren't right any more */
        }
    }
    if (unreadable && !told++)
        say("the folder %s can't be read\n",
            path ? path : path_of_dir(w.dir));
    return done;
}

/* Nothing leads to this cluster, but it is marked as used. */
static int is_lost(uint16_t c)
{
    return cluster_ok(c) && !(marks[c] & OWNED) && table[c] != CLUSTER_FREE &&
           table[c] != CLUSTER_BAD;
}

/* If entries behind the end of a directory lead to what is lost, a part of it
 * was overwritten with zeros. With "deleted" in their place it goes on. But not
 * with nonsense, and not if something there has another name now. */
static int join(uint16_t dir)
{
    struct dir_iter it;
    struct dirent d;
    struct loc l;
    int lost = 0, done = 0, end = 0;
    dir_begin(&it, dir);
    while (dir_next(&it, &d, &l) > 0) {
        end |= !d.name[0];
        if (!end || !d.name[0] || d.name[0] == DELETED ||
            (d.attr & ATTR_VOLUME))
            continue;
        if (is_nonsense(&d) || is_in_a_file(it.cluster, 0) ||
            (cluster_ok(d.cluster_lo) && (marks[d.cluster_lo] & OWNED)))
            return 0;
        lost |= is_lost(d.cluster_lo);
    }
    if (!lost || unreadable)
        return 0;
    dir_begin(&it, dir);
    while (dir_next(&it, &d, &l) > 0) {
        if (!d.name[0]) {
            d.name[0] = DELETED;
            if (loc_update(&l, &d) < 0)
                return 0;
            done = 1;
        }
    }
    if (done)
        say("the folder %s was damaged, and is right again\n",
            path_of_dir(dir));
    return done;
}

/* Give this chain a name in the root: "Found 1", or the next that is free. */
static int give_name(uint16_t first, char *name)
{
    struct found f;
    struct dirent up;
    struct loc l;
    for (;; name[6] += name[6] == '9' ? 'A' - '9' : 1) {
        if (name[6] > 'Z')
            return -1;
        name_set(&wanted, name, strlen(name));
        if (dir_find(0, 0, &f) <= 0)
            break;
    }
    int parts = new_entry(0, &f.d, &f.pos);
    if (parts < 0)
        return -1;
    f.d.cluster_lo = first;
    f.d.attr = find_parent(first, &up, &l) == 0 ? ATTR_DIR : 0;
    /* It may run into something that belongs to others. */
    uint16_t last = 0;
    for (; is_lost(first); first = table[first]) {
        marks[first] |= OWNED;
        last = first;
        if (!f.d.attr)
            f.d.size += cluster_bytes();
    }
    nsaved = 0;
    return !IS_EOC(first) && chain_link(last, 0) < 0
           ? -1 : put_entry(f.pos, parts, &f.d, 0);
}

/*
 * What to do with what nothing leads to? Of a file that wasn't written to its
 * end when the power failed, the room can be given back. But if something is
 * damaged, this can be a part of that, and gets a name. It can't come from a
 * power cut either if it is a directory that isn't empty, or if more files end
 * there than a few programs were writing. Returns 1 if something has a name
 * again, so that this has to be done once more, or -1 if it would be too much.
 */
enum fate { GIVE_BACK, DECIDE, KEEP };

static int clear_up(enum fate fate)
{
    char name[] = "Found 1", first = 0;
    int keep = fate == KEEP;
    struct dirent d;
    struct loc l;
    uint32_t lost = 0, ends = 0, n = 0, folders = 0;
    for (uint32_t c = 2; c <= fs.max_cluster; c++) {
        if (is_lost((uint16_t)c)) {
            lost++;
            ends += IS_EOC(table[c]);
            if (is_lost(table[c]))
                marks[table[c]] |= SHARED;      /* it isn't the first */
        }
    }
    for (uint32_t c = 1; lost && fate && c <= fs.max_cluster; c++) {
        uint16_t dir = c == 1 ? 0 : (uint16_t)c;
        if (is_lost(dir) && !(marks[dir] & SHARED)) {
            n++;
            if (find_parent(dir, &d, &l) < 0 || dir_empty(dir))
                continue;
            keep = 1;
            if (!is_lost(d.cluster_lo)) {       /* else it is in that one */
                marks[dir] |= TODO;
                folders++;
            }
        } else if ((!dir || (marks[dir] & FOLDER)) && is_sure(dir) &&
                   join(dir)) {
            return 1;
        }
    }
    if (!lost || unreadable)
        return 0;
    keep |= ends > 4;
    /* Much more may be in the folders. */
    if (keep && (folders ? folders : n) > 2 * A_FEW)
        return -1;

    /* Twice, because what goes in a circle has no beginning. */
    uint32_t all = fs.max_cluster - 1;
    for (uint32_t i = 0; i < 2 * all; i++) {
        uint16_t c = (uint16_t)(2 + i % all);
        if (!is_lost(c))
            continue;
        if (!keep) {
            if (fat_set(c, CLUSTER_FREE) < 0)
                return 0;
        } else if (folders ? marks[c] & TODO
                           : i >= all || !(marks[c] & SHARED)) {
            if (give_name(c, name) < 0)
                return -1;
            if (!first)
                first = name[6];
        }
    }
    if (keep)
        say(first != name[6]
            ? "what has lost its name is called /Found %c to /%s now\n"
            : "what has lost its name is called /Found %c now\n", first, name);
    else if (disk_sync() == 0 && fate)
        kprintf("%u KiB of the disk belonged to no file and are free again\n",
                lost * fs.sectors_per_cluster / 2);
    return keep;
}

/* The two FATs aren't the same. After a power cut both are right, but with one
 * that is damaged something doesn't fit. Make both like the good one, which is
 * in `table` then. -1 on an error, or if perhaps both are damaged: something is
 * only whole with the one, and something else with the other, and with that not
 * all is right either. */
static int choose_fat(uint16_t *other, uint32_t sectors)
{
    uint16_t *first = table;
    uint32_t lba = fs.fat_lba + fs.fat_sectors;
    int better = 0, perfect;
    table = other;
    go_through(LOOK, FINE_2);
    perfect = !odd;
    for (uint32_t c = 2; c <= fs.max_cluster; c++)
        perfect &= !is_lost((uint16_t)c);
    table = first;
    second = other;
    go_through(LOOK, FINE);
    second = 0;
    for (uint32_t c = 2; c <= fs.max_cluster; c++)
        better |= (marks[c] & (FINE | FINE_2)) == FINE_2;
    if (unreadable || (better && worse && !perfect))
        return -1;
    if (better) {
        table = other;
        other = first;
        lba = fs.fat_lba;
        go_through(LOOK, FINE);
        say("the disk was damaged, and is right again\n");
    }
    for (uint32_t i = 0; i < sectors; i++)
        if (memcmp(table + i * 256, other + i * 256, SECTOR_SIZE) != 0 &&
            disk_write(lba + i, 1, table + i * 256) < 0)
            return -1;
    return disk_flush();
}

/* What needs no other look at it. */
static void put_right(void)
{
    for (int i = 0; i < A_FEW && odd && go_through(NAMES, 0); i++)
        go_through(LOOK, FINE);
}

static void check(uint16_t *other, uint32_t sectors)
{
    int leave = 0;              /* don't touch anything */
    report_end = IN_FRONT;
    memset(marks, 0, fs.max_cluster + 1);
    if (fs.num_fats < 2)
        other = table;
    if (disk_read(fs.fat_lba, sectors, table) < 0 ||
        (other != table &&
         disk_read(fs.fat_lba + fs.fat_sectors, sectors, other) < 0)) {
        say("a part of it can't be read\n");
        leave = 1;
    } else if (memcmp(table, other, sectors * SECTOR_SIZE) != 0) {
        leave = choose_fat(other, sectors) < 0;
    } else {
        go_through(LOOK, FINE);
    }

    leave |= unreadable;
    if (!leave)
        put_right();
    if (damaged)
        go_through(TELL, 0);
    if (told > NAMED)
        say("and %d more\n", told - NAMED);

    /* So many names twice aren't from a power cut either. */
    enum fate fate = damaged || told > NAMED ? KEEP : DECIDE;
    int patience = 2 * A_FEW, more = 1;
    while (!leave && more && patience-- > 0) {
        more = damaged > A_FEW ? -1 : clear_up(fate);
        leave = more < 0;
        /* When all has a name, the rest is only what copy leaves. */
        fate = more ? KEEP : GIVE_BACK;
        if (!leave && !more && damaged)
            more = go_through(MEND, 0);
        if (more > 0) {
            go_through(LOOK, FINE);
            put_right();
        }
    }
    if (leave || unreadable || damaged)
        memcpy(report, hopeless, IN_FRONT);
    console_puts(report + (*report ? 0 : IN_FRONT));
}

void fat_check(void)
{
    uint32_t sectors = fs.max_cluster / 256 + 1;
    if (!fs.mounted || !disk_writable())
        return;
    uint16_t *a = kmalloc(sectors * SECTOR_SIZE);
    uint16_t *b = kmalloc(sectors * SECTOR_SIZE);
    marks = kmalloc(fs.max_cluster + 1);
    table = a;
    if (a && b && marks)
        check(b, sectors);
    table = 0;
    kfree(a);
    kfree(b);
    kfree(marks);
    fat_forget();
}

/* ---- cwd ----------------------------------------------------------------- */

int fat_cd(const char *path)
{
    char shown[sizeof(cwd_path)] = "";
    struct found f;
    if (*path != '/' && cwd_path[1])
        memcpy(shown, cwd_path, sizeof(shown));
    if (find_dir(path, &f, shown) < 0)
        return -1;
    memcpy(cwd_path, *shown ? shown : "/", *shown ? sizeof(shown) : 2);
    cwd_cluster = f.d.cluster_lo;
    return 0;
}

const char *fat_cwd(void)
{
    return cwd_path;
}

static void hold(struct fat_hold *h, uint16_t dir, const char *why)
{
    *h = (struct fat_hold){ .dir = dir, .why = why, .next = holds };
    holds = h;
}

void fat_hold_cwd(struct fat_hold *h, const char *why)
{
    hold(h, cwd_cluster, why);
}

int fat_hold_parent(struct fat_hold *h, const char *path, const char *why)
{
    struct found dir;
    if (!fs.mounted || resolve(path, PARENT, &dir, 0) < 0)
        return -1;
    hold(h, dir.d.cluster_lo, why);
    return 0;
}

int fat_has_to_wait(const struct fat_hold *h)
{
    for (const struct fat_hold *o = holds; o; o = o->next)
        if (o != h && o->alone && o->dir == h->dir)
            return 1;
    return 0;
}

void fat_release(struct fat_hold *h)
{
    for (struct fat_hold **p = &holds; *p; p = &(*p)->next)
        if (*p == h) {
            *p = h->next;
            return;
        }
}
