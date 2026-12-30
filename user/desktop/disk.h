#ifndef DESKTOP_DISK_H
#define DESKTOP_DISK_H

#include "../lib.h"

/*
 * Paths, and the work on the disk for the windows with files. This knows
 * nothing of windows. All paths begin with a slash. Where a function returns 0
 * because something is wrong, why() tells what.
 */

#define PATH_SIZE 766           /* the longest path that the kernel takes, */
#define NAME_SIZE 241           /* and the longest name that it shows */

/* ---- paths -------------------------------------------------------------- */

/* Less than 0, 0 or more, for sorting. Small and capital letters are the
 * same, as they are for the kernel. */
int compare(const char *a, const char *b);
int begins_with(const char *name, const char *start);
/* If a path leads to this folder or into it: what comes after the folder's
 * own path, "" or "/name". Else null. The case of letters outside ASCII counts
 * here, as Linux may have made two folders that only differ in that. */
const char *rest_of_path(const char *path, const char *folder);
/* Do both lead to the same? */
int same_path(const char *a, const char *b);
/* The last name in it; for "/" the name of the disk. */
const char *name_of(const char *path);
/* The folder that it is in. */
void folder_around(char folder[PATH_SIZE], const char *path);
/* folder/name. 0 if that is too long. */
int join(char path[PATH_SIZE], const char *folder, const char *name);
/* The same for something new, which gets `more` added to its name before the
 * extension, and a number if that is taken: "text copy 2.txt". */
int new_path(char path[PATH_SIZE], const char *folder, const char *name,
             const char *more, int is_folder);

/* Can something have this name? */
int is_name(const char *name);

/* ---- what goes wrong ---------------------------------------------------- */

/* A sentence. It stays until something else fails. */
const char *why(void);
int no_memory(void);            /* that is why; always 0 */
/* What the kernel has said since the last time, in the words of the desktop
 * and without the paths. "" if that is nothing. */
const char *kernel_says(void);
/* Not that: it was only a try, or about something else. */
void forget(void);

/* ---- looking ------------------------------------------------------------ */

int is_dots(const char *name);          /* "." or "..", in every folder */
/* 1, or 0 if it is gone, or -1 if that can't be found out now. */
int folder_exists(const char *path);
/* What its folder says about something. 0 if it isn't there. If only a letter
 * outside ASCII is small instead of capital there, or the other way round,
 * that is found as well: see its name. */
int look_up(const char *path, struct dir_entry *e);

/* What kind of file it is, by its icon in art.h: TEXT_FILE, PICTURE_FILE,
 * PROGRAM or OTHER_FILE. By its name, that may be 0: only its contents can
 * tell. Looking inside takes the kernel as long as reading all of it, so it
 * isn't done if the name says OTHER_FILE; -1 if it can't be done. After both,
 * why() tells why the file can't be shown. */
int kind_by_name(const char *name);
int kind_by_look(const char *path);

/* How many files and folders there are in a folder, and how large the files
 * are together. */
void measure(const char *folder, unsigned *count, unsigned *bytes);

/* ---- changing something ------------------------------------------------- */

int make_folder(const char *path);
/* Another name in the same folder. -1 if that can't be done, whatever the
 * name is. */
int give_name(const char *path, const char *new_path);
/* Move something into a folder. In the trash it gets another name if there
 * is one like it, anywhere else that is an error. `to` says where it is
 * now. */
int move_into(const char *folder, const char *path, int is_folder,
              char to[PATH_SIZE]);
/* A file, or a folder with all that is in it, to a place where there is
 * nothing yet. All of it, or nothing. */
int copy_all(const char *path, const char *to, int is_folder);

/* What has been done, and what couldn't be: for one dialog at the end. */
struct report {
    int done, failed;
    char name[NAME_SIZE];       /* of what has failed first, */
    char why[200];              /* and why */
};
void add_to_report(struct report *r, const char *path, int ok);

/* Delete something for good, or all that is in a folder, as far as that is
 * possible. The report counts each file and folder. */
void delete_all(const char *path, int is_folder, struct report *r);
void delete_inside(const char *folder, struct report *r);
/* First do this, or something else may lose its contents: what is in the
 * folder and also somewhere else, after a move that was cut short, stays only
 * there. 0 if that isn't possible: then nothing may be deleted, and the report
 * says why. */
int undo_half_moves(const char *folder, struct report *r);

#endif
