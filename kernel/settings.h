#ifndef SETTINGS_H
#define SETTINGS_H

/*
 * How somebody wants the computer to be is kept in a text file, which people
 * can change as well. It has lines such as
 *     keyboard de
 *     sound off
 *     background 14
 *     windows yes
 * and perhaps others that mean nothing here. The shell reads it at the start,
 * and user/desktop/settings.c has the window that changes it. This is how both
 * of them read a line: the desktop uses this file, too.
 */
#define SETTINGS_PATH "/settings"
#define SETTINGS_MAX  4096      /* bytes; a longer one is something else */

/* The first three hold until the computer is switched off: see
 * machine_setting in machine.h, or setting in user/screen.h. */
enum { SET_KEYBOARD, SET_SOUND, SET_BACKGROUND, SET_WINDOWS, SETTINGS };
extern const char *const setting_names[SETTINGS];

#define BACKGROUNDS     16      /* patterns, see user/desktop/draw.c */
#define GREY_BACKGROUND 3       /* if nobody has chosen another one */

/* Take the line apart that begins at text[*pos], and move *pos to the next
 * one. Returns what it is about, or SETTINGS if that is none of these. value
 * is the word after that, or "" if there isn't just one. */
#define SETTING_SIZE 12
int settings_line(const char *text, int size, int *pos,
                  char value[SETTING_SIZE]);

/* What the word means: 1 for "on" and "yes", 0 for "off" and "no", or the
 * number of the background. -1 if it makes no sense, and always for the
 * keyboard, whose names are in keyboard.c. */
int setting_value(int which, const char *word);

#endif
