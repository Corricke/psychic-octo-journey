#ifndef KERNEL_SCREEN_H
#define KERNEL_SCREEN_H

#include <stdint.h>

/*
 * One program at a time can have the screen as a picture, and with it the
 * PS/2 keyboard and the mouse. The text console goes on meanwhile, but is
 * only shown to that program. user/screen.h has the same structures and
 * says what they mean.
 */

#define SCREEN_W     512
#define SCREEN_H     342
#define SCREEN_PITCH 64

enum { EV_KEY = 1, EV_DOWN, EV_UP, EV_MOVE, EV_CONSOLE };

#define MOD_SHIFT 1
#define MOD_CTRL  2
#define MOD_ALT   4

struct event {
    int type;
    int x, y;
    int buttons;
    int mods;
    uint32_t when;
    char key[8];
};

struct pointer {
    uint16_t bits[16], mask[16];
    int hot_x, hot_y;
};

struct console_view {
    uint16_t cells[25][80];
    uint8_t goes_on[25];
    int row, col, cursor_shown;
    int marks;
    int idle;
    char running[64];
};

struct keyboard_layout {
    char name[8], country[40];
};

struct task;

int screen_has(const struct task *t);   /* does that one have it? */

/* Why can't anybody have it now? 0 if one can. */
const char *screen_problem(void);
/* The rest is for the current task. */
int screen_take(int on);
int screen_event(struct event *e, uint32_t ticks);      /* may sleep */
void screen_look(struct console_view *v);
int screen_last_message(char *text, int n);
/* Does it have anything that isn't saved? Less than 0 only asks, and anybody
 * may do that. Returns 0 if not, or else another number each time that it comes
 * to that. */
int screen_unsaved(int yes);

/* A character of what the kernel says. 0 if that is for the console: the
 * current task doesn't have the screen. */
int screen_message(char c);

void screen_release(struct task *t);    /* if it has the screen */
void screen_panic(void);        /* text again, at any moment, for good */
void screen_tick(void);         /* from the timer interrupt */

/* From the handlers of keyboard and mouse. These two return 0 if nobody has
 * the screen: then the key is for the console. */
int screen_key(const char *key);
int screen_push(int dx, int dy);        /* move the pointer that far */
void screen_point(int x, int y);        /* or to this dot */
/* Each mouse has its own buttons. Any of them counts. */
enum mouse { MOUSE_PS2, MOUSE_HOST, MOUSE_KEYS, MICE };
int screen_buttons(enum mouse which, int buttons);

#endif
