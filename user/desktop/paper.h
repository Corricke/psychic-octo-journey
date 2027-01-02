#ifndef DESKTOP_PAPER_H
#define DESKTOP_PAPER_H

#include "desktop.h"
#include "disk.h"
#include "print.h"

/*
 * What is written or drawn in a window, and the file for it: this is what
 * Notes and Paint have in common. It does the title with its dot, Save and
 * Save As with all their questions, the one when the window is closed, and
 * what others do to the file meanwhile.
 */

/* The first thing in the data of such a window. */
struct paper {
    const struct paper_kind *kind;
    /* As in its kind, but for one of these it can be something else. */
    const char *what, *ending;
    struct window *w;
    struct paper *next;
    char path[PATH_SIZE];       /* empty if it isn't on the disk */
    char name[256];             /* what the title says */
    struct dir_entry entry;     /* the file, when it was read or written */
    unsigned seen;              /* machine.disk_changes at the last look */
};

struct paper_kind {
    const char *what;           /* "text", for the questions */
    const char *ending;         /* of its name on the disk: ".txt" */
    int (*is_changed)(struct window *w);        /* since it was saved */
    int (*is_empty)(struct window *w);  /* so that nothing would be lost */
    /* Now it is saved, or with 0 it isn't any more. */
    void (*set_saved)(struct window *w, int saved);
    /* Before it is written there: 1 if that is all right, 0 if not, or -1 if
     * another name with the usual ending is wanted instead. May be missing. */
    int (*prepare)(struct window *w, const char *path);
    int (*write)(struct window *w, int fd);     /* 1 if that has worked */
    void (*renamed)(struct window *w);          /* may be missing */
};

/* With a file, or as something new if path is empty: then this is its name, and
 * from the second one on there is a number behind it. */
void paper_init(struct paper *p, const struct paper_kind *kind,
                const char *path, const char *fresh);
/* It has its window. From now on the paper has to know about the file. */
void paper_opened(struct paper *p, struct window *w);
/* If this file has a window already, that comes to the front: 1. But if
 * somebody else has written to the file, and nobody here, the window is closed
 * and the file has to be read again. 1 also if the path is too long, which has
 * been said then. */
int paper_is_open(const struct paper_kind *kind, const char *path);

void paper_title(struct paper *p);      /* after every change */
void paper_tick(struct paper *p);       /* for tick */
int paper_can_save(const struct paper *p);
/* These two return 1 if all of it is safely on the disk now. */
int paper_save(struct paper *p);
int paper_save_as(struct paper *p);
/* Ask what to do with changes. 0 if the window has to stay open. */
int paper_may_close(struct paper *p);
void paper_closed(struct paper *p);     /* its window is going away */
/* For Save as PDF: what it is, its name without the ending, and its path. */
void paper_prints(const struct paper *p, const char *what,
                  struct printing *to);

/* Where something new belongs: beside this file, or if that is "" or in the
 * trash, in the folder that is in front. */
void folder_beside(char folder[PATH_SIZE], const char *path);
/* Ask for a name until a file can be written there, or not any more: 0. What is
 * there already is asked about. `text` is the beginning of the question: "Save
 * this text in". Both the folder and `name` have the first answer. A name that
 * has no ending gets this one, and with `always` one with another ending as
 * well. */
int ask_for_path(const char *text, char folder[PATH_SIZE], char name[256],
                 const char *ending, int always, char path[PATH_SIZE]);

/* “name” what: with what the kernel has said about it. */
void complain_about(const char *name, const char *what);

#endif
