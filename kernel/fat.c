#include "fat.h"
#include "ata.h"
#include "heap.h"
#include "console.h"
#include "string.h"

/*
 * Changes are ordered so that stopping halfway, through an error or a
 * power cut, leaves at worst some clusters marked used that no file owns,
 * the FAT copies differing, or parts of a deleted file's long name. New data
 * is written before a directory entry points at it, and old clusters are
 * freed only after nothing points at them any more.
 */

#define SECTOR_SIZE 512
#define NO_SECTOR   0xFFFFFFFFu

#define ENTRIES_PER_SECTOR (SECTOR_SIZE / 32)
#define DIR_MAX_ENTRIES    65536u       /* FAT's own limit */

#define ATTR_RDONLY 0x01
#define ATTR_VOLUME 0x08
#define ATTR_DIR    0x10
#define ATTR_LFN    0x0F
#define ATTR_MASK   0x3F

#define CLUSTER_FREE 0x0000
#define CLUSTER_EOC  0xFFFF
#define IS_EOC(c)    ((c) >= 0xFFF8)

struct dirent {
    uint8_t  name[11];
    uint8_t  attr;
    uint8_t  reserved[8];
    uint16_t cluster_hi;
    uint16_t mtime;
    uint16_t mdate;
    uint16_t cluster_lo;
    uint32_t size;
} __attribute__((packed));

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
    struct dir_iter first;      /* its first long-name entry, or itself */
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
static char cwd_path[128] = "/";

static uint8_t sector_buf[SECTOR_SIZE];

static uint8_t fat_buf[SECTOR_SIZE];    /* one sector of the FAT, */
static uint32_t fat_buf_sector;         /* this one, or NO_SECTOR */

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
    if (ata_read(0, 1, sector_buf) < 0)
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

    if (ata_read(part_lba, 1, sector_buf) < 0)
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
    fat_buf_sector = NO_SECTOR;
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

/* ---- FAT (cluster chain) access ------------------------------------- */

/* Cluster numbers come from the disk, so none is used without this. */
static int cluster_ok(uint32_t cluster)
{
    return cluster >= 2 && cluster <= fs.max_cluster;
}

static uint32_t cluster_lba(uint16_t cluster)
{
    return fs.data_lba + (uint32_t)(cluster - 2) * fs.sectors_per_cluster;
}

static int fat_load(uint16_t cluster)
{
    uint32_t sector = cluster / 256;
    if (fat_buf_sector == sector)
        return 0;
    fat_buf_sector = NO_SECTOR;
    if (ata_read(fs.fat_lba + sector, 1, fat_buf) < 0)
        return -1;
    fat_buf_sector = sector;
    return 0;
}

/* The FAT entry of a cluster, or -1. */
static int fat_get(uint16_t cluster)
{
    if (!cluster_ok(cluster) || fat_load(cluster) < 0)
        return -1;
    return rd16(fat_buf + cluster % 256 * 2);
}

static int fat_set(uint16_t cluster, uint16_t value)
{
    if (!cluster_ok(cluster) || fat_load(cluster) < 0)
        return -1;
    fat_buf[cluster % 256 * 2] = (uint8_t)value;
    fat_buf[cluster % 256 * 2 + 1] = (uint8_t)(value >> 8);
    for (uint32_t f = 0; f < fs.num_fats; f++) {
        if (ata_write(fs.fat_lba + f * fs.fat_sectors + fat_buf_sector, 1,
                      fat_buf) < 0) {
            fat_buf_sector = NO_SECTOR;
            return -1;
        }
    }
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

/* Claim a free cluster as the end of a chain. 0 if there is none. */
static uint16_t cluster_alloc(void)
{
    for (uint32_t n = 2; n <= fs.max_cluster; n++) {
        uint16_t c = (uint16_t)fs.next_free;
        fs.next_free = c < fs.max_cluster ? c + 1u : 2;
        int entry = fat_get(c);
        if (entry < 0)
            return 0;
        if (entry == CLUSTER_FREE)
            return fat_set(c, CLUSTER_EOC) < 0 ? 0 : c;
    }
    return 0;                   /* disk full */
}

static void chain_free(uint16_t cluster)
{
    /* Ends at any value that isn't a cluster. A chain that loops ends
     * too: its start is free by then. */
    while (cluster_ok(cluster)) {
        int next = fat_get(cluster);
        if (next < 0 || fat_set(cluster, CLUSTER_FREE) < 0) {
            console_puts("disk error: some space was not freed\n");
            return;
        }
        cluster = (uint16_t)next;
    }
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
    if (ata_read(where->lba, 1, sector_buf) < 0)
        return -1;
    memcpy(d, sector_buf + where->off, sizeof(*d));
    it->entry++;
    return 1;
}

/* Like dir_next, but only files and directories; 0 also at the end
 * marker. Fills where->first. */
static int dir_next_file(struct dir_iter *it, struct dirent *d,
                         struct loc *where)
{
    int in_long_name = 0;
    struct dir_iter here, first;

    for (;;) {
        here = *it;
        int r = dir_next(it, d, where);
        if (r <= 0)
            return r;
        if (d->name[0] == 0x00)
            return 0;
        if (d->name[0] == 0xE5) {
            in_long_name = 0;
        } else if ((d->attr & ATTR_MASK) == ATTR_LFN) {
            if (!in_long_name)
                first = here;
            in_long_name = 1;
        } else if (d->attr & ATTR_VOLUME) {
            in_long_name = 0;
        } else {
            where->first = in_long_name ? first : here;
            return 1;
        }
    }
}

/* ---- names and paths -------------------------------------------------- */

static void format_name(const uint8_t *raw, char *out)
{
    int n = 8, ext = 3;         /* lengths without the padding */
    while (n > 0 && raw[n - 1] == ' ')
        n--;
    while (ext > 0 && raw[8 + ext - 1] == ' ')
        ext--;
    memcpy(out, raw, (uint32_t)n);
    if (ext) {
        out[n++] = '.';
        memcpy(out + n, raw + 8, (uint32_t)ext);
        n += ext;
    }
    out[n] = '\0';
}

/* Convert one path component (length len) to padded 8.3 form. -1 if it
 * doesn't have that form. */
static int to_83(const char *name, int len, uint8_t *out)
{
    memset(out, ' ', 11);
    if (name[0] == '.' && (len == 1 || (len == 2 && name[1] == '.'))) {
        memcpy(out, name, (uint32_t)len);
        return 0;
    }

    int n = 0, end = 8;
    for (int i = 0; i < len; i++) {
        char c = name[i];
        if (c == '.') {
            if (n == 0 || end == 11)
                return -1;      /* no base name, or a second dot */
            n = 8;
            end = 11;
            continue;
        }
        if (n == end)
            return -1;
        out[n++] = (uint8_t)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    return n ? 0 : -1;
}

/* May a new file have this name? Existing ones from other systems can be
 * odder than this, and still have to be found. */
static int name_ok(const uint8_t *name83)
{
    int padding = 0;
    if (name83[0] == ' ')
        return 0;               /* nothing before the dot */
    for (int i = 0; i < 11; i++) {
        uint8_t c = name83[i];
        if (i == 8)
            padding = 0;
        if (c < ' ' || c > '~' || strchr("\"*+,:;<=>?[\\]|", c) ||
            (padding && c != ' '))
            return 0;
        padding = c == ' ';
    }
    return 1;
}

/* Look up one 8.3 name in a directory. Returns 1 if found, 0 if not, -1
 * if the directory can't be read. */
static int dir_find(uint16_t dir_cluster, const uint8_t *name83,
                    struct dirent *out, struct loc *where)
{
    /* "." and ".." don't exist as entries in the root directory. */
    if (dir_cluster == 0 && name83[0] == '.') {
        memset(out, 0, sizeof(*out));
        memset(where, 0, sizeof(*where));
        out->attr = ATTR_DIR;
        return 1;
    }

    struct dir_iter it;
    struct dirent d;
    int r;
    dir_begin(&it, dir_cluster);
    while ((r = dir_next_file(&it, &d, where)) > 0) {
        if (memcmp(d.name, name83, 11) == 0) {
            *out = d;
            return 1;
        }
    }
    return r;
}

/*
 * Resolve a path. With last83 set, resolves to the containing directory
 * and copies the final component there; otherwise resolves the full path.
 * Returns the directory/file via *out (for the root directory, a
 * synthetic DIR entry with cluster 0 and where->lba 0). 0 on success, or
 * -1 and the reason in resolve_error.
 */
static const char *resolve_error;
static const char read_error[] = "read error";

static int resolve(const char *path, struct dirent *out, struct loc *where,
                   uint8_t *last83)
{
    memset(out, 0, sizeof(*out));
    memset(where, 0, sizeof(*where));
    out->attr = ATTR_DIR;
    out->cluster_lo = *path == '/' ? 0 : cwd_cluster;
    resolve_error = last83 ? "bad path" : "no such file or directory";
    while (*path == '/')
        path++;

    while (*path) {
        int len = 0;
        while (path[len] && path[len] != '/')
            len++;

        uint8_t name83[11];
        if (to_83(path, len, name83) < 0)
            return -1;
        path += len;
        while (*path == '/')
            path++;

        if (!(out->attr & ATTR_DIR))
            return -1;          /* path component is a file */
        if (last83 && !*path) {
            /* `out` currently holds the parent directory. */
            memcpy(last83, name83, 11);
            return 0;
        }
        int found = dir_find(out->cluster_lo, name83, out, where);
        if (found < 0)
            resolve_error = read_error;
        if (found <= 0)
            return -1;
    }
    return last83 ? -1 : 0;
}

/* ---- read side --------------------------------------------------------- */

/* Resolve a directory, or say what is wrong with it. */
static int find_dir(const char *path, struct dirent *d)
{
    struct loc where;
    if (!mounted())
        return -1;
    if (resolve(path, d, &where, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }
    if (!(d->attr & ATTR_DIR)) {
        kprintf("not a directory: %s\n", path);
        return -1;
    }
    return 0;
}

int fat_list(const char *path, uint32_t *pos, struct fat_entry *e)
{
    struct dirent d;
    if (find_dir(path, &d) < 0)
        return -1;

    /* Go back to where the last call stopped. */
    struct dir_iter it;
    uint32_t in_cluster = *pos;
    int r = 1;
    dir_begin(&it, d.cluster_lo);
    if (it.cluster) {
        in_cluster %= entries_per_cluster();
        while (r > 0 && it.visited < *pos / entries_per_cluster())
            r = dir_next_cluster(&it);
    }
    it.sector = in_cluster / ENTRIES_PER_SECTOR;
    it.entry = in_cluster % ENTRIES_PER_SECTOR;

    struct loc l;
    if (r > 0)
        r = dir_next_file(&it, &d, &l);
    if (r > 0) {
        *pos = it.visited * entries_per_cluster() +
               it.sector * ENTRIES_PER_SECTOR + it.entry;
        format_name(d.name, e->name);
        e->is_dir = (d.attr & ATTR_DIR) != 0;
        e->size = d.size;
    } else if (r < 0) {
        console_puts("read error\n");
    }
    return r;
}

int fat_is_file(const char *path)
{
    struct dirent d;
    struct loc where;
    if (!fs.mounted)
        return 0;
    if (resolve(path, &d, &where, 0) < 0)
        return resolve_error == read_error ? -1 : 0;
    return !(d.attr & ATTR_DIR);
}

static int chain_read(uint16_t cluster, uint8_t *dst, uint32_t size)
{
    for (;;) {
        for (uint32_t s = 0; size && s < fs.sectors_per_cluster; s++) {
            uint32_t n = size < SECTOR_SIZE ? size : SECTOR_SIZE;
            if (!cluster_ok(cluster) ||
                ata_read(cluster_lba(cluster) + s, 1, sector_buf) < 0)
                return -1;
            memcpy(dst, sector_buf, n);
            dst += n;
            size -= n;
        }
        if (!size)
            return 0;
        int next = next_cluster(cluster);
        if (next <= 0)
            return -1;          /* chain shorter than the file */
        cluster = (uint16_t)next;
    }
}

void *fat_read_file(const char *path, uint32_t *size)
{
    struct dirent d;
    struct loc where;
    if (!mounted())
        return 0;
    if (resolve(path, &d, &where, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return 0;
    }
    if (d.attr & ATTR_DIR) {
        kprintf("%s is a directory\n", path);
        return 0;
    }

    uint8_t *buf = kmalloc(d.size ? d.size : 1);
    if (!buf) {
        console_puts("out of memory\n");
        return 0;
    }
    if (chain_read(d.cluster_lo, buf, d.size) < 0) {
        console_puts("read error\n");
        kfree(buf);
        return 0;
    }
    *size = d.size;
    return buf;
}

/* ---- write side --------------------------------------------------------- */

static int loc_update(const struct loc *l, const struct dirent *d)
{
    if (ata_read(l->lba, 1, sector_buf) < 0)
        return -1;
    memcpy(sector_buf + l->off, d, sizeof(*d));
    return ata_write(l->lba, 1, sector_buf);
}

static int cluster_zero(uint16_t cluster)
{
    memset(sector_buf, 0, SECTOR_SIZE);
    for (uint32_t s = 0; s < fs.sectors_per_cluster; s++)
        if (ata_write(cluster_lba(cluster) + s, 1, sector_buf) < 0)
            return -1;
    return 0;
}

/* Find a slot for a new entry, extending a full directory. The root has
 * a fixed size and can't grow. Returns -1 with a message on failure. */
static int dir_free_slot(uint16_t dir_cluster, struct loc *where)
{
    struct dir_iter it;
    struct dirent d;
    int r;
    dir_begin(&it, dir_cluster);
    while ((r = dir_next(&it, &d, where)) > 0)
        if (d.name[0] == 0x00 || d.name[0] == 0xE5)
            return 0;
    if (r < 0) {
        console_puts("read error\n");
        return -1;
    }
    if (dir_cluster == 0 ||
        (it.visited + 1) * entries_per_cluster() >= DIR_MAX_ENTRIES) {
        console_puts("directory full\n");
        return -1;
    }

    uint16_t c = cluster_alloc();
    if (!c || cluster_zero(c) < 0) {
        chain_free(c);
        console_puts("disk full or write error\n");
        return -1;
    }
    if (fat_set(it.cluster, c) < 0) {
        console_puts("write error\n");
        return -1;              /* may be linked in one FAT: don't free */
    }
    where->lba = cluster_lba(c);
    where->off = 0;
    return 0;
}

/* Allocate a chain and write `size` bytes of data into it.
 * Returns the first cluster, or 0 (with chain freed) on failure. */
static uint16_t chain_write(const uint8_t *src, uint32_t size)
{
    uint32_t cluster_bytes = fs.sectors_per_cluster * SECTOR_SIZE;
    uint16_t first = 0, prev = 0;

    while (size) {
        uint16_t c = cluster_alloc();
        if (!first)
            first = c;
        if (!c || (prev && fat_set(prev, c) < 0)) {
            if (c != first)
                chain_free(c);
            goto fail;
        }

        /* Whole sectors straight from the data, the rest padded. */
        uint32_t chunk = size < cluster_bytes ? size : cluster_bytes;
        uint32_t whole = chunk / SECTOR_SIZE, rest = chunk % SECTOR_SIZE;
        if (whole && ata_write(cluster_lba(c), whole, src) < 0)
            goto fail;
        if (rest) {
            memset(sector_buf, 0, SECTOR_SIZE);
            memcpy(sector_buf, src + whole * SECTOR_SIZE, rest);
            if (ata_write(cluster_lba(c) + whole, 1, sector_buf) < 0)
                goto fail;
        }
        src += chunk;
        size -= chunk;
        prev = c;
    }
    return first;

fail:
    chain_free(first);
    return 0;
}

/* Find where a file or directory is, or would go. Returns whether it
 * exists (filling *d and *where if so), or -1 with a message. */
static int find_target(const char *path, struct dirent *parent,
                       uint8_t *name83, struct dirent *d, struct loc *where)
{
    if (!mounted())
        return -1;
    if (resolve(path, parent, where, name83) < 0 || name83[0] == '.') {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }
    int exists = dir_find(parent->cluster_lo, name83, d, where);
    if (exists < 0) {
        console_puts("read error\n");
    } else if (!exists && !name_ok(name83)) {
        kprintf("bad path: %s\n", path);
        return -1;
    }
    return exists;
}

/* The same for a file that is to be written. */
static int find_writable(const char *path, struct dirent *parent,
                         uint8_t *name83, struct dirent *d, struct loc *where)
{
    int exists = find_target(path, parent, name83, d, where);
    if (exists > 0 && (d->attr & (ATTR_DIR | ATTR_RDONLY))) {
        kprintf("%s is %s\n", path,
                d->attr & ATTR_DIR ? "a directory" : "read-only");
        return -1;
    }
    return exists;
}

int fat_is_missing(const char *path)
{
    struct dirent parent, d;
    struct loc where;
    uint8_t name83[11];
    return fs.mounted && resolve(path, &parent, &where, name83) == 0 &&
           (parent.attr & ATTR_DIR) &&
           dir_find(parent.cluster_lo, name83, &d, &where) == 0;
}

int fat_check_write(const char *path)
{
    struct dirent parent, d;
    struct loc where;
    uint8_t name83[11];
    return find_writable(path, &parent, name83, &d, &where);
}

int fat_write_file(const char *path, const void *data, uint32_t size)
{
    struct dirent parent, d;
    struct loc where;
    uint8_t name83[11];
    int exists = find_writable(path, &parent, name83, &d, &where);
    if (exists < 0)
        return -1;
    if (!exists) {
        if (dir_free_slot(parent.cluster_lo, &where) < 0)
            return -1;
        memset(&d, 0, sizeof(d));
        memcpy(d.name, name83, 11);
    }

    /* The old contents stay until the new ones are safely in place. */
    uint16_t old = d.cluster_lo;
    uint16_t first = chain_write(data, size);
    if (size && !first) {
        kprintf("disk full or write error: %s not saved\n", path);
        return -1;
    }
    d.cluster_lo = first;
    d.cluster_hi = 0;
    d.size = size;
    if (loc_update(&where, &d) < 0) {
        kprintf("write error: %s not saved\n", path);
        return -1;              /* unclear which chain is in use: keep both */
    }
    chain_free(old);
    return 0;
}

/* 1 if a directory has no entries but "." and "..", 0 if it has, -1 if it
 * can't be read. */
static int dir_empty(uint16_t cluster)
{
    struct dir_iter it;
    struct dirent d;
    struct loc l;
    int r;
    dir_begin(&it, cluster);
    while ((r = dir_next_file(&it, &d, &l)) > 0)
        if (d.name[0] != '.')
            return 0;
    return r < 0 ? -1 : 1;
}

int fat_rm(const char *path)
{
    struct dirent d;
    struct loc where;
    if (!mounted())
        return -1;
    if (resolve(path, &d, &where, 0) < 0) {
        kprintf("%s: %s\n", resolve_error, path);
        return -1;
    }

    const char *problem = 0;
    if (where.lba == 0 || d.name[0] == '.')
        problem = "not a removable name";
    else if (d.attr & ATTR_RDONLY)
        problem = "read-only";
    else if (d.attr & ATTR_DIR) {
        int empty = dir_empty(d.cluster_lo);
        if (d.cluster_lo == cwd_cluster)
            problem = "current directory";
        else if (empty <= 0)
            problem = empty < 0 ? "read error" : "directory not empty";
    }
    if (problem) {
        kprintf("cannot remove %s: %s\n", path, problem);
        return -1;
    }

    /* Delete the entry together with the long-name entries before it, in
     * one write as far as they share its sector. */
    uint16_t cluster = d.cluster_lo;
    struct dir_iter it = where.first;
    struct loc l;
    do {
        if (dir_next(&it, &d, &l) <= 0) {
            console_puts("read error\n");
            return -1;
        }
    } while (l.lba != where.lba);
    int rc = ata_read(where.lba, 1, sector_buf);
    for (uint32_t off = l.off; off <= where.off; off += 32)
        sector_buf[off] = 0xE5;
    if (rc < 0 || ata_write(where.lba, 1, sector_buf) < 0) {
        console_puts("write error\n");
        return -1;
    }
    chain_free(cluster);

    /* The file is gone. Tidy up a long name that began further ahead. */
    it = where.first;
    while (dir_next(&it, &d, &l) > 0 && l.lba != where.lba) {
        d.name[0] = 0xE5;
        loc_update(&l, &d);
    }
    return 0;
}

int fat_mkdir(const char *path)
{
    struct dirent parent, d;
    struct loc where;
    uint8_t name83[11];
    int exists = find_target(path, &parent, name83, &d, &where);
    if (exists < 0)
        return -1;
    if (exists) {
        kprintf("already exists: %s\n", path);
        return -1;
    }
    if (dir_free_slot(parent.cluster_lo, &where) < 0)
        return -1;

    uint16_t c = cluster_alloc();
    if (!c || cluster_zero(c) < 0)
        goto fail;

    /* "." and ".." entries in the new directory's first sector. */
    struct dirent dots[2];
    memset(dots, 0, sizeof(dots));
    memset(dots[0].name, ' ', 11);
    memset(dots[1].name, ' ', 11);
    dots[0].name[0] = dots[1].name[0] = dots[1].name[1] = '.';
    dots[0].attr = dots[1].attr = ATTR_DIR;
    dots[0].cluster_lo = c;
    dots[1].cluster_lo = parent.cluster_lo;
    memset(sector_buf, 0, SECTOR_SIZE);
    memcpy(sector_buf, dots, sizeof(dots));
    if (ata_write(cluster_lba(c), 1, sector_buf) < 0)
        goto fail;

    memset(&d, 0, sizeof(d));
    memcpy(d.name, name83, 11);
    d.attr = ATTR_DIR;
    d.cluster_lo = c;
    if (loc_update(&where, &d) == 0)
        return 0;
    c = 0;                      /* the entry may be on the disk: don't free */

fail:
    chain_free(c);
    console_puts("disk full or write error\n");
    return -1;
}

/* ---- cwd ----------------------------------------------------------------- */

/* Work out the new cwd_path from a path argument, handling "." and "..".
 * -1 if it doesn't fit. */
static int cwd_apply(const char *path)
{
    char next[sizeof(cwd_path)];
    uint32_t n = 0;             /* length without the root's '/' */

    if (*path != '/' && cwd_path[1]) {
        n = strlen(cwd_path);
        memcpy(next, cwd_path, n);
    }
    while (*path) {
        while (*path == '/')
            path++;
        uint32_t len = 0;
        while (path[len] && path[len] != '/')
            len++;

        if (len == 2 && path[0] == '.' && path[1] == '.') {
            while (n && next[--n] != '/')
                ;
        } else if (len && !(len == 1 && path[0] == '.')) {
            if (n + 1 + len + 1 > sizeof(next))
                return -1;
            next[n++] = '/';
            for (uint32_t i = 0; i < len; i++) {
                char c = path[i];
                next[n++] = (char)(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
            }
        }
        path += len;
    }
    if (n == 0)
        next[n++] = '/';
    next[n] = '\0';
    memcpy(cwd_path, next, n + 1);
    return 0;
}

int fat_cd(const char *path)
{
    struct dirent d;
    if (find_dir(path, &d) < 0)
        return -1;
    if (cwd_apply(path) < 0) {
        console_puts("path too long\n");
        return -1;
    }
    cwd_cluster = d.cluster_lo;
    return 0;
}

const char *fat_cwd(void)
{
    return cwd_path;
}
