#ifndef DESKTOP_FILES_H
#define DESKTOP_FILES_H

#include "disk.h"

/* What the windows for files (files.c) and the one with what has been found in
 * them (search.c) have in common. */

/* The part above a list: how many things are in it, if that isn't less than 0,
 * and two lines at its foot. */
#define HEADER 18
void draw_count(int count, int width);

/* A date in one number, and how it is shown in lists: so wide. */
unsigned time_of(const struct dir_entry *e);
#define DATE_W 96
void draw_date(int x, int y, unsigned when);

/* The same picture as this icon, but for a list. */
int small_icon(int icon);

/* Open something as what its icon says it is. 0 if nothing here can show it:
 * see why. A folder gets a window of this kind (see view in files.c), and
 * programs run, but only one of those that are counted in *ran. */
#define LAST_VIEW -1            /* as somebody wanted it last */
int open_thing(const char *path, int icon, int view, int *ran);

/* In search.c: a window for all that has this word in it, in a folder and
 * further down. */
void search_folder(const char *folder, const char *word);

#endif
