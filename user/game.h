#ifndef USER_GAME_H
#define USER_GAME_H

#include "lib.h"

/*
 * What the games share: the screen, keys, time, sound and high scores.
 *
 * A game draws all that it shows, after every step and every key, but only
 * into memory. What differs from the screen is then sent while the game
 * waits, so that it is smooth over a serial line, too.
 */

#define ROWS 24                 /* there are terminals with no more */
#define COLS 79                 /* writing the 80th would wrap */

/* The numbers of the ANSI escapes. A background can't be BRIGHT. */
enum { BLACK, RED, GREEN, YELLOW, BLUE, MAGENTA, CYAN, WHITE, BRIGHT };
#define ON(back) ((back) << 4)          /* BRIGHT + RED + ON(WHITE) */

void draw_clear(void);
/* These return the column after what they have drawn. The text is ASCII, a
 * byte for each column. Nobody checks that it fits into ROWS and COLS. */
int draw(int row, int col, int color, const char *text);
int draw_number(int row, int col, int color, unsigned v);
/* The top row, and the bottom one. The score is kept for the high scores. */
void draw_status(const char *title, unsigned score, int level);
void draw_help(const char *keys);

enum {
    KEY_UP = 256, KEY_DOWN, KEY_RIGHT, KEY_LEFT,        /* W S D A, too */
    KEY_QUIT,                   /* Ctrl-C, or the console is gone */
    KEY_TIME,                   /* no key: the time is up */
    KEY_OTHER,                  /* nothing for the game, but draw again */
};

/* The next key, letters in lower case; KEY_TIME when ticks() gets to due.
 * That is no limit if it is 0. */
int game_key(unsigned due);
void game_wait(unsigned due);   /* leave the keys for later */

/* When a step has just been due, get the time of the next one. */
unsigned next_due(unsigned due, unsigned ticks_per_step);

extern int turn_based;          /* -t: time doesn't matter */

#define LEVELS 10
int game_level(int steps);      /* so many above the one it began with */

unsigned game_random(unsigned n);       /* less than n */

/* A tune plays while the game goes on. */
struct note {
    unsigned short hz, ticks;   /* {0, 0} after the last one */
};
void game_sound(const struct note *tune);

/* Halt the game with a box over it. Returns KEY_QUIT, 'n' for a new game or,
 * unless this one is over, the key that it goes on with. */
int game_menu(const char *title, int over);

/* Run a game: play() plays it once and returns KEY_QUIT, or 'n' to be called
 * again. The result is for main() to return. */
int game_run(const char *name, const char *args, int (*play)(void));

#endif
