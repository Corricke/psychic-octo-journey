#ifndef DESKTOP_DISK_H
#define DESKTOP_DISK_H

#include "../lib.h"
#include "letter.h"

/*
 * Paths, and the work on the disk for the windows with files. This knows
 * nothing of windows. All paths begin with a slash. Where a function returns 0
 * because something is wrong, why() tells what.
 */

#define PATH_SIZE 766           /* the longest path that the kernel takes, */
#define NAME_SIZE 241           /* and the longest name that it shows */

/* ---- paths -------------------------------------------------------------- */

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
/* What was at `from` is at `to` now: change a path that leads there, or into
 * it. 0 if this one doesn't, or would get too long. */
int follow(char path[PATH_SIZE], const char *from, const char *to);
/* folder/name. 0 if that is too long. */
int join(char path[PATH_SIZE], const char *folder, const char *name);
/* The same for something new, which gets `more` added to its name before the
 * ending, and a number if that is taken: "text copy 2.txt". */
int new_path(char path[PATH_SIZE], const char *folder, const char *name,
             const char *more, int is_folder);

/* Take the spaces away that are around a name. Returns where it begins. */
const char *trim(char *name);
/* Can something have this name? */
int is_name(const char *name);
/* Is this the path that only the trash can have? Then why() says so. */
int is_for_trash(const char *path);

/* ---- what goes wrong ---------------------------------------------------- */

/* A sentence. It stays until something else fails. */
const char *why(void);
int because(const char *sentence);      /* that is why; always 0 */
extern const char gone[];               /* this one: it isn't there any more */
int no_memory(void);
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
/* A number made of all that is known about it, and of this name and the number
 * before. */
unsigned entry_mark(unsigned mark, const char *name,
                    const struct dir_entry *e);
/* Nobody has written to this file between the two looks at it. */
int is_unchanged(const struct dir_entry *a, const struct dir_entry *b);
/* All that is in a file, with a NUL behind it, to be freed later. Null if it
 * can't be read: then why() says why. */
char *read_all(const char *path, int *size);

#define HISTORY "/web/history"

/* What kind of file it is, by its icon in art.h: TEXT_FILE, BASIC_FILE,
 * PICTURE_FILE (for Paint), WEB_PICTURE (which Paint can't read, but Web
 * shows it), WEB_FILE, PDF_FILE, SHEET_FILE, PROGRAM or OTHER_FILE. By its
 * name, that may be 0: only its contents can tell, but not that it is a
 * WEB_FILE, other than the one with the history of Web, or a SHEET_FILE. Nobody
 * looks inside if the name says PDF_FILE or OTHER_FILE; -1 if that can't be
 * done. After both, why() tells why the file can't be shown. */
int kind_by_name(const char *name);
int kind_by_look(const char *path);

/* ---- what can take long ------------------------------------------------- */

/*
 * The functions for that call one like this before each file and folder, and
 * before each piece of a large file, with its path and how much of the work
 * that is. If it returns 0, they stop and return -1. It lets others go on, who
 * may change the same folders and what why() says.
 */
typedef int may_go_on(const char *path, int part);
#define ONE 16                  /* each file or folder is so much, */
static inline int part_of(unsigned size)
{
    return ONE + (int)(size / 1024);    /* and copying its contents, too */
}

/* All that is in a folder. */
struct contents {
    unsigned count, bytes;      /* of all files together */
    int parts;                  /* to copy them */
    unsigned mark;              /* another one after any change in there */
};
int measure(const char *folder, struct contents *c, may_go_on *go_on);

/* ---- changing something ------------------------------------------------- */

int make_folder(const char *path);
/* A folder, and only if nothing is in it. */
int remove_empty(const char *folder);
/* Another name in the same folder. -1 if that can't be done, whatever the
 * name is. */
int give_name(const char *path, const char *new_path);
/* Would this folder be put into itself, or into one that is in it? */
int is_into_itself(const char *folder, const char *path);
/* Move something into a folder. In the trash it gets another name if there
 * is one like it, anywhere else that is an error. `to` says where it is
 * now. 2 if its name can't be shown, and it has another short one now. */
int move_into(const char *folder, const char *path, int is_folder,
              char to[PATH_SIZE]);
/* A file of so many bytes, to a place where there is nothing. All of it, or
 * nothing. With `look`, or if it takes long, it sees once more whether there is
 * still nothing, right before the end. */
int copy_file(const char *path, const char *to, unsigned size, int look,
              may_go_on *go_on);
/* A folder with all that is in it. If this returns 0 or -1, a part of the copy
 * may be there, which take_back deletes, as far as that is possible. That can't
 * be stopped, and the parts are less than 0. why() stays as it is, unless
 * take_back returns 0. */
int copy_folder(const char *path, const char *to, may_go_on *go_on);
int take_back(may_go_on *go_on);

/* What has been done, and what couldn't be: for one dialog at the end. */
struct report {
    int done, failed;
    char name[NAME_SIZE];       /* of what has failed first, */
    char why[200];              /* and why */
};
void add_to_report(struct report *r, const char *path, int ok);

/* Delete something for good, or all that is in a folder, as far as that is
 * possible. The report counts each file and folder. 1 unless stopped. */
int delete_all(const char *path, int is_folder, struct report *r,
               may_go_on *go_on);
int delete_inside(const char *folder, struct report *r, may_go_on *go_on);
/* First do this, or something else may lose its contents: what is in the
 * folder and also somewhere else, after a move that was cut short, stays only
 * there. Returns how much there is in the folder, or 0 if nothing may be
 * deleted: it was stopped, or it isn't possible, and then the report says
 * why. */
int undo_half_moves(const char *folder, struct report *r, may_go_on *go_on);

#endif
