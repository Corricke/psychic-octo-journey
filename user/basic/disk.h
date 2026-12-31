#ifndef BASIC_DISK_H
#define BASIC_DISK_H

#include "basic.h"

/*
 * For hosts that run on OctoOS: the files of a program are those on the disk.
 * The interpreter itself doesn't know this. These do what struct basic_host
 * wants, with the path of a file. `name` is what the program calls it, for the
 * sentence that is returned if something is wrong. The kernel has often said
 * more about that.
 */
int disk_exists(const char *path);
const char *disk_read(const char *path, const char *name, struct basic *b);
const char *disk_write(const char *path, const char *name, const char *bytes,
                       int n, int add);
const char *disk_remove(const char *path, const char *name);

#endif
