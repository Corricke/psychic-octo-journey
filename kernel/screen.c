#include "screen.h"
#include "console.h"
#include "gfx.h"
#include "io.h"
#include "keyboard.h"
#include "mouse.h"
#include "string.h"
#include "task.h"
#include "timer.h"
#include "vga.h"

static struct task *volatile owner;     /* who has the screen, or 0 */

/*
 * What is going on, in one place, for tests/octo.py: it finds this in the
 * machine's memory, to know when the machine has taken in what it was sent
 * and has nothing more to do.
 */
struct {
    int x, y;                   /* the pointer */
    int buttons;                /* that are down, of all mice together */
    /* Running totals: keys and clicks, and ticks at which the program slept
     * in screen_event and nothing was there for it. */
    uint32_t queued, quiet;
} screen_state;

/* ---- events ------------------------------------------------------------- */

/*
 * Keys and clicks wait in the queue. Movements don't: if the pointer isn't
 * where the program was told last, and nothing else waits, it is time for an
 * EV_MOVE. So it is if Shift, Ctrl or Alt have changed while a button is down,
 * as that can mean something else then. EV_CONSOLE works in the same way.
 */
#define QUEUE 64
static struct event queue[QUEUE];
static uint32_t head, tail;     /* running totals */
static int up_owed;             /* an EV_DOWN has got in, its EV_UP hasn't */

static int told_x, told_y, told_buttons, told_mods;
static int told_console;        /* and it hasn't looked since */
static int last_type;           /* of the last event it got */
static uint32_t moved_at;
static int held[MICE];          /* the buttons of each */

static int waiting;             /* the program sleeps in screen_event */
static uint32_t asked;          /* when it was there last */

#define PATIENCE (5 * TIMER_HZ)

static void event(struct event *e, int type, const char *key)
{
    static int by_keys;         /* the button */
    memset(e, 0, sizeof(*e));
    e->type = type;
    e->x = screen_state.x;
    e->y = screen_state.y;
    e->buttons = screen_state.buttons;
    e->mods = keyboard_mods();
    /* Ctrl and Alt together can stand for AltGr. What that makes is a
     * character like any other. */
    if ((uint8_t)*key >= ' ')
        e->mods &= MOD_SHIFT;
    /* With the space bar, Ctrl is only a part of the button, until that has
     * been let go. */
    if (type == EV_DOWN)
        by_keys = held[MOUSE_KEYS];
    if (type != EV_KEY && by_keys)
        e->mods &= ~MOD_CTRL;
    e->when = timer_ticks();
    memcpy(e->key, key, strlen(key));
}

/* There is something for the program. */
static void call(void)
{
    if (waiting)
        asked = timer_ticks();
    waiting = 0;
    task_wakeup(queue);
}

/* If the queue is full, this is lost. But the place for an EV_UP is kept
 * from its EV_DOWN on, or a button could seem to be down for ever. */
static void post(int type, const char *key)
{
    uint32_t others = type == EV_UP ? 0 : type == EV_DOWN ? 1
                                        : (uint32_t)up_owed;
    if (head - tail + others >= QUEUE || (type == EV_UP && !up_owed))
        return;
    if (type != EV_KEY)
        up_owed = type == EV_DOWN;
    event(&queue[head++ % QUEUE], type, key);
    screen_state.queued++;
    call();
}

/* Get the next event, if there is one. The two kinds that can come again
 * and again take turns. */
static int next(struct event *e)
{
    int mods = keyboard_mods();
    int moved = screen_state.x != told_x || screen_state.y != told_y ||
                screen_state.buttons != told_buttons ||
                (told_buttons && mods != told_mods);
    int console = !told_console && vga_changed();

    if (tail != head) {
        *e = queue[tail++ % QUEUE];
    } else if (moved && !(console && last_type == EV_MOVE)) {
        event(e, EV_MOVE, "");
        e->when = moved_at;
    } else if (console) {
        event(e, EV_CONSOLE, "");
        told_console = 1;
    } else {
        return 0;
    }
    last_type = e->type;
    if (e->type != EV_KEY && e->type != EV_CONSOLE) {
        told_x = e->x;
        told_y = e->y;
        told_buttons = e->buttons;
        told_mods = mods;
    }
    return 1;
}

int screen_event(struct event *e, uint32_t ticks)
{
    uint32_t start = timer_ticks();
    int got, r = 0;
    uint32_t flags = irq_save();
    while (!(got = next(e)) && !r) {
        waiting = 1;
        r = task_sleep_until(queue, start, ticks);
        waiting = 0;
    }
    asked = timer_ticks();
    irq_restore(flags);
    return got ? 1 : r < 0 ? -1 : 0;
}

/* ---- keyboard and mouse ------------------------------------------------- */

int screen_key(const char *key)
{
    if (!owner)
        return 0;
    /* The way out if the program doesn't react to anything any more. */
    if (*key == CTRL('\\') && !waiting && timer_ticks() - asked > PATIENCE)
        task_kill(owner, KILL_USER);
    post(EV_KEY, key);
    return 1;
}

static int clamp(int v, int size)
{
    return v < 0 ? 0 : v >= size ? size - 1 : v;
}

void screen_point(int x, int y)
{
    x = clamp(x, SCREEN_W);
    y = clamp(y, SCREEN_H);
    if (!owner || (x == screen_state.x && y == screen_state.y))
        return;
    screen_state.x = x;
    screen_state.y = y;
    moved_at = timer_ticks();
    gfx_point(x, y);
    call();
}

int screen_push(int dx, int dy)
{
    screen_point(screen_state.x + dx, screen_state.y + dy);
    return owner != 0;
}

int screen_buttons(enum mouse which, int buttons)
{
    int now = 0, before = screen_state.buttons;
    if (!owner)
        return 0;
    held[which] = buttons;
    for (int i = 0; i < MICE; i++)
        now |= held[i];
    screen_state.buttons = now;
    if ((now ^ before) & 1)
        post(now & 1 ? EV_DOWN : EV_UP, "");
    if (now != before)
        call();
    return 1;
}

/* ---- the console -------------------------------------------------------- */

void screen_look(struct console_view *v)
{
    vga_look(v);
    v->idle = console_idle();
    memset(v->running, 0, sizeof(v->running));
    memcpy(v->running, console_front(), strlen(console_front()));
    told_console = 0;
}

/* What the kernel has said to the program: if it is too much, the last of
 * it. */
static char said[1024];
static int said_len;

/* The first character that begins at `from` or after it. */
static int whole(int from)
{
    while (from < said_len && (said[from] & 0xC0) == 0x80)
        from++;
    return from;
}

int screen_message(char c)
{
    if (!screen_has(task_current()))
        return 0;
    if (said_len == sizeof(said)) {
        int from = whole(said_len / 2);
        said_len -= from;
        memmove(said, said + from, (uint32_t)said_len);
    }
    said[said_len++] = c;
    return 1;
}

int screen_last_message(char *text, int n)
{
    int from = said_len < n ? 0 : whole(said_len - (n - 1));
    n = said_len - from;
    memcpy(text, said + from, (uint32_t)n);
    text[n] = '\0';
    said_len = 0;
    return n;
}

int screen_unsaved(int yes)
{
    static int unsaved, count;
    if (yes > 0 && !unsaved)
        unsaved = ++count;
    if (yes == 0)
        unsaved = 0;
    return unsaved;
}

/* ---- who has it --------------------------------------------------------- */

int screen_has(const struct task *t)
{
    return t == owner;
}

const char *screen_problem(void)
{
    if (owner)
        return "another program has the screen";
    return gfx_there() ? 0 : "this computer has no VGA";
}

int screen_take(int on)
{
    if (!on) {
        if (!screen_has(task_current()))
            return -1;
        screen_release(owner);
        return 0;
    }
    if (screen_has(task_current()))
        return 0;
    if (screen_problem())
        return -1;

    head = tail = 0;
    up_owed = 0;
    memset(held, 0, sizeof(held));
    screen_state.x = told_x = SCREEN_W / 2;
    screen_state.y = told_y = SCREEN_H / 2;
    screen_state.buttons = told_buttons = 0;
    told_console = last_type = 0;
    said_len = 0;
    asked = timer_ticks();

    gfx_on();
    gfx_point(screen_state.x, screen_state.y);
    owner = task_current();
    mouse_on();
    return 0;
}

void screen_release(struct task *t)
{
    if (!screen_has(t))
        return;
    owner = 0;                  /* from here on, keys are for the console */
    waiting = 0;
    screen_unsaved(0);
    mouse_off();
    gfx_off();
}

void screen_panic(void)
{
    owner = 0;
    gfx_off();
}

void screen_tick(void)
{
    if (!owner)
        return;
    gfx_tick();
    /* This is also what keeps somebody who prints a lot from waking the
     * program for every character. */
    if (waiting && !told_console && vga_changed())
        call();
    screen_state.quiet += waiting && owner->state == TASK_BLOCKED;
}
