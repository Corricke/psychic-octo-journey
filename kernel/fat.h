#ifndef FAT_H
#define FAT_H

#include <stdint.h>
#include "rtc.h"

/*
 * FAT16 driver for the first FAT partition in the MBR. Supports
 * subdirectories and a current working directory; paths use '/' and may
 * be absolute or relative. A name has up to 255 characters. It keeps its
 * case, but is found in any, and by its short 8.3 form as well.
 */

int fat_mount(void);            /* 0 on success */

struct fat_entry {
    char name[256];
    int is_dir;
    uint32_t size;
    struct datetime modified;   /* as on the disk, so maybe nonsense */
};

/* Get the next entry of a directory ("" is the cwd). *pos says where to
 * continue: 0 to start, then what the last call left there. Returns 1, 0
 * at the end, or -1 with a message. Nothing else is remembered between
 * calls, so the caller may sleep while the directory changes. */
int fat_list(const char *path, uint32_t *pos, struct fat_entry *e);
int fat_is_file(const char *path);      /* quietly; -1 on a read error */
/* Is there nothing at this path, in a directory that does exist? */
int fat_is_missing(const char *path);
void *fat_read_file(const char *path, uint32_t *size); /* kmalloc'd */

/* Could fat_write_file(path) work? Says why not and returns -1, else
 * returns whether the file exists already. */
int fat_check_write(const char *path);
int fat_write_file(const char *path, const void *data, uint32_t size);
int fat_rm(const char *path);
int fat_mkdir(const char *path);
/* Give a file or directory another name, or move it into the directory
 * `to`. A file that is in the way is replaced. */
int fat_rename(const char *from, const char *to);

int fat_cd(const char *path);
const char *fat_cwd(void);      /* e.g. "/", "/docs"; 255 characters at most */

#endif
