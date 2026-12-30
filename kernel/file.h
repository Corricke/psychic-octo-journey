#ifndef FILE_H
#define FILE_H

#include <stdint.h>
#include "fat.h"

/*
 * Open files: the console, a FAT file, one end of a pipe, or something on
 * the network. They are reference counted, because a pipeline shares them
 * between the shell and several processes; each process holds its own table
 * of them (task.h).
 *
 * A FAT file is read piece by piece, the first one when it is opened: then
 * a small file is in memory as a whole. Whatever others do to it, the reader
 * gets what it held at that moment. Writes collect in memory, and go to the
 * disk whenever there is a full piece, but only when the last reference is
 * closed does the file get them; appended data is added to whatever it holds
 * at that point.
 */

#define O_RDONLY 0
#define O_WRONLY 1              /* create or truncate */
#define O_APPEND 2              /* create or add to the end */
#define O_TRY    3              /* read, but no message if it isn't there */

/* The current directory, '/' and a path from a program, which can be as long
 * as a name gets: longer than a command line. */
#define PATH_MAX   (2 * NAME_SIZE)

struct file;

/* Make a path absolute, in out[PATH_MAX]. -1 if it is too long. */
int file_path(const char *path, char *out);

struct file *file_console(void);
struct file *file_open(const char *path, int mode);     /* 0 on failure */
int file_pipe(struct file **rd, struct file **wr);      /* 0 on success */

struct file *file_ref(struct file *f);
int file_close(struct file *f);         /* -1 if the data was not saved */
/* Closing f won't save it, and will say why, unless why is "". If it is a
 * pipe, its reader gets an error in the place of the end. */
void file_discard(struct file *f, const char *why);
#define INCOMPLETE "it would not be complete"   /* the reason, mostly */
/* The program that wrote this has failed by itself. If that was before its
 * first byte, as after a mistake in its arguments, a file stays as it was, and
 * the reader of a pipe gets an error. So does he after any crash: he can't know
 * what is missing. A file at least has what was written. */
void file_failed(struct file *f, int crashed);

/* These may sleep, or let others run. They return the byte count, 0 at the
 * end of the data, or -1 on error or when the calling task has been killed.
 * An error can come after a part of a file has been read. */
int file_read(struct file *f, void *dst, uint32_t n);
int file_write(struct file *f, const void *src, uint32_t n);

/* Would file_read return at once, or does it come to that within so many
 * ticks? 1 if so, which includes the end of the data; 0 or -1 if not. */
int file_wait(struct file *f, uint32_t ticks);

int file_is_console(const struct file *f);

/* What the network puts behind a descriptor: see net.h. */
#define POLL_READ  0x00001      /* can be read without waiting */
#define POLL_WRITE 0x10000      /* there is room for 4 KiB */

struct socket_ops {
    int (*read)(void *s, uint8_t *dst, uint32_t n);
    int (*write)(void *s, const uint8_t *src, uint32_t n);
    uint32_t (*ready)(void *s);         /* POLL_ bits */
    void (*close)(void *s, int abort);  /* abort: the program was killed */
};
struct file *file_socket(const struct socket_ops *ops, void *s);
void *file_get_socket(const struct file *f, const struct socket_ops *ops);
uint32_t file_ready(struct file *f);    /* for others than those: always */

#endif
