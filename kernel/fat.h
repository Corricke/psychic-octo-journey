#ifndef FAT_H
#define FAT_H

#include <stdint.h>

/*
 * FAT16 driver for the first FAT partition in the MBR. Supports
 * subdirectories and a current working directory; paths use '/' and may
 * be absolute or relative. Names are plain 8.3 (no long file names).
 */

int fat_mount(void);            /* 0 on success */

struct fat_entry {
    char name[13];              /* "NAME.EXT" */
    int is_dir;
    uint32_t size;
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

int fat_cd(const char *path);
const char *fat_cwd(void);      /* e.g. "/", "/DOCS" */

#endif
