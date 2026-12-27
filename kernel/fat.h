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

/* Get the index'th entry of a directory ("" is the cwd). Returns 1, 0 past
 * the last entry, or -1 with a message. Nothing is remembered between
 * calls, so the caller may sleep while the directory changes. */
int fat_list(const char *path, uint32_t index, struct fat_entry *e);
int fat_is_file(const char *path);      /* quietly */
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
