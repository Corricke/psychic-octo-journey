#ifndef FAT_H
#define FAT_H

#include <stdint.h>
#include "rtc.h"

/*
 * FAT16 driver for the first FAT partition in the MBR. Supports
 * subdirectories and a current working directory; paths use '/' and may
 * be absolute or relative, and are in UTF-8. A name has up to 255
 * characters. It keeps its case, but is found in any, and by its short 8.3
 * form as well.
 */

/* Room for 255 characters, as many as a name or the path of the current
 * directory can have, of up to 3 bytes, and the NUL. No name that is shown
 * here has characters of 4. */
#define NAME_SIZE (255 * 3 + 1)

int fat_mount(void);            /* 0 on success */
/* Look at all that is on the disk, before anybody opens a file, and put right
 * what a power cut or something else has left. */
void fat_check(void);
/* What that has said, for the first who asks: then it is forgotten. At most
 * n - 1 bytes and a NUL. Returns how many. */
int fat_report(char *text, uint32_t n);

struct fat_entry {              /* also in user/syscall.h: struct dir_entry */
    char name[256];
    int is_dir;
    uint32_t size;
    struct datetime modified;   /* as on the disk, so maybe nonsense */
    uint32_t start;             /* the cluster where its contents begin: what
                                 * has two names after a move that an error has
                                 * cut short has it twice. 0 if it is empty */
};

/* Get the next entry of a directory ("" is the cwd). *pos says where to
 * continue: 0 to start, then what the last call left there. Returns 1, 0
 * at the end, or -1 with a message. Nothing else is remembered between
 * calls, so the caller may sleep while the directory changes. */
int fat_list(const char *path, uint32_t *pos, struct fat_entry *e);
int fat_is_file(const char *path);      /* quietly; -1 on a read error */
/* The same, and how large it is. */
int fat_find_file(const char *path, uint32_t *size);
/* Is there nothing at this path, in a directory that does exist, so that a
 * file could be made there? */
int fat_is_missing(const char *path);

/*
 * Files are read and written in pieces of this size, as nobody else gets a
 * turn while the disk works. The last piece of a file can be shorter.
 */
#define FAT_PIECE 65536u        /* a cluster never has more */

/* A file that is being read. It stays as it was when it was opened, whoever
 * changes or removes it. */
struct fat_reader {
    uint32_t size, pos;
    uint16_t first;             /* where its contents begin on the disk, */
    uint16_t at;                /* and the cluster that was read last */
    int unnamed;                /* only readers have this chain now */
    struct fat_reader *next;
};
int fat_open(const char *path, struct fat_reader *r);   /* -1: says why */
/* The next n bytes, which have to be there. After -1, with a message, only
 * fat_close makes sense. */
int fat_read(struct fat_reader *r, void *to, uint32_t n);
void fat_close(struct fat_reader *r);           /* fine if it isn't open */
void *fat_read_file(const char *path, uint32_t *size); /* kmalloc'd */

/* What is being written, and has no name yet: all zeros to begin with. */
struct fat_writer {
    uint16_t first, last;       /* the clusters so far */
    uint32_t size;
};
/* Write the next piece. -1 if there is no room or on an error, without a
 * message. Then all of them are gone. */
int fat_write(struct fat_writer *w, const void *piece);
void fat_drop(struct fat_writer *w);    /* give the room back */

/* Could a file be written there? Says why not and returns -1, else returns
 * whether it exists already. */
int fat_check_write(const char *path);
/* Give all that has been written, and `size` bytes more, up to a piece, this
 * name. A file that has it is replaced. If this fails, that is as it was, and
 * w is dropped. */
int fat_save(const char *path, struct fat_writer *w, const void *data,
             uint32_t size);
int fat_write_file(const char *path, const void *data, uint32_t size);

/* The same, but add it to the file. Its last cluster is seldom full, and what
 * is added goes on in it. So the first bytes of w, or of data if there are none
 * in w, have to be room for the bytes that are in that cluster: as many as
 * fat_tail says now. (It returns -1 with a message if the file can't be
 * written, and 0 if there is none.) data is changed; it has room for a
 * piece, except if all of it is in there. */
int fat_tail(const char *path);
int fat_append(const char *path, struct fat_writer *w, void *data,
               uint32_t size);

/* A file or an empty directory. */
int fat_rm(const char *path, int read_only_too);
int fat_mkdir(const char *path);
/* Give a file or directory another name, or move it into the directory
 * `to`. A file that is in the way is replaced, or else it is an error. */
int fat_rename(const char *from, const char *to, int replace);

/* In KiB. NO_NUMBER is left if nobody knows, for want of a filesystem or
 * after a read error. */
#define NO_NUMBER 0xFFFFFFFFu
void fat_space(uint32_t *total, uint32_t *left);
/* Goes up with every change of a file or directory, and when one that was gone
 * already gives its room back. */
uint32_t fat_changes(void);

int fat_cd(const char *path);
const char *fat_cwd(void);      /* e.g. "/", "/docs"; in NAME_SIZE */

/* Whoever will come back to a directory by its path holds it meanwhile, so
 * that it can't be moved or removed. `why` says that to the user. */
struct fat_hold {
    uint16_t dir;
    const char *why;
    int alone;                  /* others can't save files in it now */
    struct fat_hold *next;
};
void fat_hold_cwd(struct fat_hold *h, const char *why);
/* The directory that a file is in, or will be. -1 if there is none. */
int fat_hold_parent(struct fat_hold *h, const char *path, const char *why);
/* Has somebody else the directory for himself, so that h has to wait? */
int fat_has_to_wait(const struct fat_hold *h);
void fat_release(struct fat_hold *h);   /* fine if it doesn't hold any */

#endif
