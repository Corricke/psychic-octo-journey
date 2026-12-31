#include "console.h"
#include "vga.h"
#include "serial.h"
#include "screen.h"
#include "shell.h"
#include "string.h"
#include "io.h"
#include "task.h"
#include "timer.h"
#include "utf8.h"

#define INBUF_SIZE 4096         /* room for a good-sized paste */
#define KEY_QUIT   CTRL('\\')

#define GAP        0x100        /* in inbuf: input was lost before this key */
#define PAUSE      0x200        /* and this one took its time to come */

static volatile uint16_t inbuf[INBUF_SIZE];
static volatile uint32_t in_head, in_tail;      /* running totals */
/* since when inbuf is nearly full and nobody takes a key, by two clocks:
 * timer_ticks() and timer_own() */
static volatile uint32_t full_since, full_own;

static volatile int lost;       /* input was lost since the last key in inbuf */
static int gap;                 /* a key with GAP has been taken */
static uint32_t last_input;     /* when the last key came */

static volatile int fg_job;
static struct task *sounding;   /* who has the speaker on, or 0 */
static int silent;              /* it would, but nobody wants to hear it */

static int muted;
static uint32_t printed;        /* characters, a running total */
static uint32_t others;         /* those that weren't from the shell */

/* Where we are in an escape sequence. */
enum esc { TEXT, GOT_ESC, IN_CSI, SKIP_ONE };

/* While a program in raw mode has the screen, what all others print waits
 * here: the last of it, if that is a lot. It is kept as plain text. Colours
 * and the like were meant for another screen, and what is left of them
 * would be somebody else's. */
static char held[4096];
static uint32_t held_end;       /* a running total, up to a point: see hold */
static enum esc held_esc;
static int held_rest;           /* bytes that a character still needs */
static int at_once;             /* hold nothing back */

/* The line being typed for a program, or the rest of one still to be
 * read. It belongs to whoever is in the foreground and not to a reader,
 * as there can be several and each can be killed at any point. */
static char line[1024];        /* fewer rows than the screen has */
static uint32_t line_len, line_pos;
static int line_done;
static uint32_t shown;          /* its characters right before the cursor */
static enum esc line_esc;

void console_init(void)
{
    vga_init();
    serial_init();
}

/* Have programs in the foreground asked for raw input? 0 if not, or RAW_KEYS,
 * RAW_ALL or both. */
static int fg_raw(void)
{
    struct task *tasks = task_table();
    int raw = 0;
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state != TASK_FREE && tasks[i].job == fg_job)
            raw |= tasks[i].raw;
    return raw;
}

/* Does this key end the program in the foreground? */
static int is_end(char c)
{
    return c == KEY_QUIT || (c == CTRL('c') && !(fg_raw() & RAW_ALL));
}

/* Is there so little room left that the serial port asks for a pause? */
static int nearly_full(void)
{
    return in_head - in_tail > INBUF_SIZE - SPARE_ROOM;
}

static void count_from_now(void)
{
    full_since = timer_ticks();
    full_own = timer_own();
}

/* Does what the current task prints have to wait? */
static int holding(void)
{
    struct task *t = task_current();
    return !at_once && !(t->raw && t->job == fg_job) && fg_raw();
}

/* Does this character belong to an escape sequence? */
static int in_sequence(enum esc *state, int c)
{
    if (c == 27) {
        *state = GOT_ESC;
        return 1;
    }
    if (c >= ' ' && c < 0x80 && *state != TEXT) {
        if (*state == GOT_ESC && (c == '[' || c == 'O')) {
            *state = c == '[' ? IN_CSI : SKIP_ONE;
            return 1;
        }
        if (*state != GOT_ESC) {
            if (*state == SKIP_ONE || c >= '@')
                *state = TEXT;
            return 1;
        }
    }
    *state = TEXT;              /* that was just the Esc key */
    return 0;
}

/* Keep it for later, if it is text. */
static void hold(uint8_t c)
{
    if (in_sequence(&held_esc, c))
        return;
    held_rest = held_rest && (c & 0xC0) == 0x80 ? held_rest - 1 : utf8_rest(c);
    if ((c < ' ' && c != '\n' && c != '\r' && c != '\t') || c == 0x7F)
        return;
    held[held_end++ % sizeof(held)] = (char)c;
    if (held_end == 3 * sizeof(held))   /* or it could begin at 0 again */
        held_end -= sizeof(held);
}

void console_putc(char c)
{
    if (muted)
        return;
    if (holding()) {
        hold((uint8_t)c);
        return;
    }
    printed++;
    others += task_current()->job != 0;
    vga_putc(c);
    serial_putc(c);
}

static void put(const char *s)
{
    while (*s)
        console_putc(*s++);
}

/* What the kernel says, as opposed to what programs print. The one that has
 * the screen as a picture shows it in its own way, or doesn't. */
static void say(char c, void *arg)
{
    (void)arg;
    if (!screen_message(c))
        console_putc(c);
}

void console_puts(const char *s)
{
    while (*s)
        say(*s++, 0);
}

void console_wrap(void)
{
    console_putc('\n');
    vga_goes_on(1);
}

void console_mute(int on)
{
    muted = on;
}

uint32_t console_others(void)
{
    return others;
}

int console_partial(void)
{
    return holding() ? held_rest || held_esc != TEXT : vga_partial();
}

/* Print what was held back, if the screen is free again. It gets rows of its
 * own, and begins with a whole line, or at least with a whole character. */
static void show_held(void)
{
    uint32_t end = held_end, i = 0;
    if (!end || (fg_raw() && !at_once))
        return;
    held_end = 0;
    if (vga_column())
        console_putc('\n');
    if (end > sizeof(held)) {
        i = end - sizeof(held);
        uint32_t line = i;
        while (line < end && held[line++ % sizeof(held)] != '\n')
            ;
        if (line < end)
            i = line;
        while ((held[i % sizeof(held)] & 0xC0) == 0x80 && i < end)
            i++;
        put("...\n");
    }
    for (; i < end; i++)
        console_putc(held[i % sizeof(held)]);
    if (vga_column())
        console_putc('\n');
}

void console_plain(void)
{
    /* That one first: it can bring back the colours from before. */
    if (vga_other())
        put("\x1b[?1049l");
    put("\x1b[0m\x1b[?25h\x1b[?2004l");
}

void console_panic(void)
{
    screen_panic();
    muted = 0;
    at_once = 1;
    console_plain();
    show_held();
}

int console_room(void)
{
    /* What there is no room for can wait. But if the program in front
     * hasn't made any for a second, it may never do so: then keep looking
     * at what comes in, as it might be Ctrl-C. The time that a slow disk
     * took doesn't count: nobody can run then. But if that goes on for ten
     * seconds, Ctrl-C matters more, as it's how to stop such a program. */
    if (nearly_full() && fg_job &&
        (timer_own() - full_own > TIMER_HZ ||
         timer_ticks() - full_since > 10 * TIMER_HZ))
        return INBUF_SIZE;
    return (int)(INBUF_SIZE - (in_head - in_tail));
}

/* Is that a later byte of a character? */
static int is_rest(uint32_t i)
{
    return (inbuf[i % INBUF_SIZE] & 0xC0) == 0x80;
}

void console_input(char c)
{
    /* If the job has just ended by itself, this is for the shell, which may
     * be running a script. */
    if (fg_job && is_end(c) && task_kill_job(fg_job)) {
        in_tail = in_head;      /* typed ahead for the dying job */
        lost = 0;
        return;
    }

    if (in_head - in_tail == INBUF_SIZE) {
        lost = 1;
        if (c != CTRL('c'))
            return;
        /* That matters more than the character before it. */
        while (is_rest(--in_head) && in_head != in_tail)
            ;
    }
    int pause = (int32_t)(timer_arrival() - last_input) > PASTE_TICKS;
    last_input = timer_ticks();
    inbuf[in_head % INBUF_SIZE] = (uint16_t)((uint8_t)c | (lost ? GAP : 0) |
                                             (pause ? PAUSE : 0));
    lost = 0;
    if (!nearly_full())
        count_from_now();
    in_head++;
    task_wakeup(inbuf);
}

int console_type(const char *text, int n)
{
    int done = 0;
    uint32_t flags = irq_save();
    /* This isn't console_room, which also counts what it only wants to look
     * at. Ctrl-C has to get through, however much is waiting. */
    while (done < n && (in_head - in_tail + utf8_rest((uint8_t)text[done]) <
                        INBUF_SIZE ||
                        text[done] == CTRL('c') || text[done] == KEY_QUIT))
        console_input(text[done++]);
    irq_restore(flags);
    return done;
}

void console_forget(void)
{
    uint32_t flags = irq_save();
    uint32_t end = in_tail;
    /* Somebody may have read the first part of a character. */
    while (end != in_head && is_rest(end))
        end++;
    in_head = end;
    serial_irq();               /* now there is room for more */
    irq_restore(flags);
}

int console_idle(void)
{
    return !fg_job && in_head == in_tail && shell_is_idle();
}

const char *console_front(void)
{
    struct task *tasks = task_table(), *last = 0;
    for (int i = 0; i < MAX_TASKS; i++)
        if (fg_job && tasks[i].job == fg_job &&
            (tasks[i].state == TASK_READY || tasks[i].state == TASK_BLOCKED) &&
            (!last || tasks[i].pid > last->pid))
            last = &tasks[i];
    return last ? last->file : "";
}

/* The functions from here to console_getc need interrupts disabled. */

static int take_key(void)
{
    int c = inbuf[in_tail % INBUF_SIZE];
    if (c & GAP)
        gap = 1;
    if (in_head - in_tail == INBUF_SIZE)
        last_input = timer_ticks();     /* waiting in the UART is no pause */
    count_from_now();
    in_tail++;
    serial_irq();               /* now there is room for more */
    return (uint8_t)c;
}

/* If a key is waiting, drop it and everything typed before it. */
static int take_until(char key)
{
    int found = 0;
    for (uint32_t i = in_tail; i != in_head; i++) {
        if ((char)inbuf[i % INBUF_SIZE] == key) {
            in_tail = i + 1;
            found = 1;
        }
    }
    serial_irq();
    return found;
}

static void line_reset(void)
{
    line_len = line_pos = 0;
    line_done = 0;
    line_esc = TEXT;
    shown = 0;
}

/* How many bytes at the end of the line are one character, in UTF-8. */
static uint32_t last_char(void)
{
    uint32_t n = 1;
    while (n < 4 && n < line_len && (line[line_len - n] & 0xC0) == 0x80)
        n++;
    return n <= 1u + (uint32_t)utf8_rest((uint8_t)line[line_len - n]) ? n : 1;
}

/* Add a key to the line, with echo. Cursor keys and the like are skipped:
 * there is no moving around in this line. It goes on in the next row after
 * VGA_COLS columns on any screen, as in the shell: terminals disagree about
 * what a full row does, and backspace doesn't get back over the edge. */
static void line_key(int c)
{
    static uint32_t before;     /* what was printed up to the last echo */
    if (printed != before)
        shown = 0;              /* somebody else has moved the cursor */
    if (in_sequence(&line_esc, c))
        return;

    if (c == '\r' || c == '\n') {
        line[line_len++] = '\n';        /* always fits: see below */
        line_done = 1;
        if (line_len == 1 || vga_column())      /* not after a full row */
            console_putc('\n');
        else
            vga_goes_on(0);
    } else if (c == CTRL('d')) {
        line_done = 1;          /* hand over what there is, maybe nothing */
    } else if (c == '\b' || c == 0x7F) {
        if (line_len) {
            line_len -= last_char();
            if (vga_column())
                put("\b \b");
            else if (shown)
                put("\x1b[A\x1b[79C\x1b[K");
            if (shown)
                shown--;
        }
    } else if (c >= ' ' || c == '\t') {
        int col = vga_column();
        line[line_len++] = (char)c;
        console_putc(c == '\t' ? ' ' : (char)c);  /* one column to erase */
        if (vga_column() != col)
            shown++;
        if (vga_column() == VGA_COLS && !vga_partial())
            console_wrap();
        /* The rest of it comes as the next piece. No character is cut in
         * two, but what isn't UTF-8 may never come to its end. */
        if (line_len == sizeof(line) ||
            (line_len > sizeof(line) - 4 && !vga_partial()))
            line_done = 1;
    }
    before = printed;
}

void console_set_fg(int job)
{
    uint32_t flags = irq_save();
    if (job != fg_job) {
        fg_job = job;
        /* Its job isn't in front any more. But whoever has the screen may
         * always be heard. */
        if (sounding && !screen_has(sounding)) {
            timer_tone(0);
            sounding = 0;
        }
        line_reset();
        task_wakeup(&fg_job);
        full_own = timer_own(); /* it hasn't had its second yet */
        serial_irq();           /* see console_room: this may change it */
        /* Ctrl-C typed while the program was still being loaded. */
        if (job && (take_until(KEY_QUIT) ||
                    (is_end(CTRL('c')) && take_until(CTRL('c')))))
            task_kill_job(job);
    }
    irq_restore(flags);
    show_held();                /* a raw program may have lost the screen */
}

/* Add what has been typed to the line, until that is complete. */
static void fill_line(void)
{
    /* Not if this task has just been killed: what follows the Ctrl-C is for
     * the shell. */
    while (!line_done && in_head != in_tail && !task_current()->killed) {
        line_key(take_key());
        if (line_done)
            task_wakeup(inbuf);
    }
}

/* Sleep until this task may have a key to take, or a line if it isn't in raw
 * mode. Returns 1, 0 if that takes more than so many ticks, -1 if killed. */
static int wait_input(int whole_line, uint32_t ticks)
{
    struct task *t = task_current();
    uint32_t start = timer_ticks();
    for (;;) {
        int mine = t->job == fg_job;
        if (mine && whole_line)
            fill_line();
        if (mine && !t->killed && (whole_line ? line_done
                                              : in_head != in_tail))
            return 1;
        int r = task_sleep_until(mine ? (const volatile void *)inbuf : &fg_job,
                                 start, ticks);
        if (r)
            return r < 0 ? -1 : 0;
    }
}

int console_getc(void)
{
    uint32_t flags = irq_save();
    int c = wait_input(0, FOREVER) < 0 ? -1 : take_key();
    irq_restore(flags);
    return c;
}

int console_gap(void)
{
    int was = gap;
    gap = 0;
    return was;
}

int console_pause(void)
{
    return in_head != in_tail && inbuf[in_tail % INBUF_SIZE] & PAUSE;
}

int console_waiting(uint32_t ticks)
{
    uint32_t flags = irq_save();
    int r = wait_input(0, ticks);
    irq_restore(flags);
    return r;
}

int console_read(char *dst, uint32_t n)
{
    struct task *t = task_current();
    int got = 0;
    if (n == 0)
        return 0;

    uint32_t flags = irq_save();
    if (wait_input(!t->raw, FOREVER) < 0) {
        got = -1;
    } else if (t->raw) {
        while ((uint32_t)got < n && in_head != in_tail && !t->killed)
            dst[got++] = (char)take_key();
    } else {
        while ((uint32_t)got < n && line_pos < line_len)
            dst[got++] = line[line_pos++];
        if (line_pos == line_len)
            line_reset();
    }
    irq_restore(flags);
    return got;
}

int console_ready(uint32_t ticks)
{
    uint32_t flags = irq_save();
    int r = wait_input(!task_current()->raw, ticks);
    irq_restore(flags);
    return r;
}

int console_set_raw(int raw)
{
    struct task *t = task_current();
    int front = t->job == fg_job;
    if (front || !raw)
        t->raw = raw;
    show_held();
    return front ? 0 : -1;
}

int console_tone(uint32_t hz)
{
    struct task *t = task_current();
    if ((t->job != fg_job && !screen_has(t)) ||
        (hz && (hz < TONE_MIN || hz > TONE_MAX)))
        return -1;
    if (hz || t == sounding) {  /* the tones of others go on */
        timer_tone(silent ? 0 : hz);
        sounding = hz ? t : 0;
    }
    return 0;
}

int console_sound(int on)
{
    if (on >= 0)
        silent = !on;
    if (silent)
        timer_tone(0);
    return !silent;
}

void console_release(struct task *t)
{
    int raw = t->raw;
    screen_release(t);
    if (t == sounding) {
        timer_tone(0);
        sounding = 0;
    }
    t->raw = 0;
    /* The screen was its own. If another one still has it, too, then this
     * is held back, and nothing is left of it. */
    if (raw && t->job == fg_job)
        console_plain();
    show_held();
}

int console_interrupted(void)
{
    uint32_t flags = irq_save();
    int hit = !fg_job && take_until(CTRL('c'));
    irq_restore(flags);
    return hit;
}

static void format_uint(emit_fn emit, void *arg, uint32_t v, unsigned base,
                        int min_digits)
{
    char buf[16];
    int i = 0;
    do {
        unsigned d = v % base;
        buf[i++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
        v /= base;
    } while (v);
    while (i < min_digits)
        buf[i++] = '0';
    while (i--)
        emit(buf[i], arg);
}

static void format_str(emit_fn emit, void *arg, const char *s)
{
    while (*s)
        emit(*s++, arg);
}

void vformat(emit_fn emit, void *arg, const char *fmt, va_list ap)
{
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            emit(*fmt, arg);
            continue;
        }
        fmt++;
        switch (*fmt) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            format_str(emit, arg, s ? s : "(null)");
            break;
        }
        case 'c':
            emit((char)va_arg(ap, int), arg);
            break;
        case 'd': {
            int v = va_arg(ap, int);
            if (v < 0)
                emit('-', arg);
            format_uint(emit, arg, v < 0 ? 0u - (uint32_t)v : (uint32_t)v,
                        10, 1);
            break;
        }
        case 'u':
            format_uint(emit, arg, va_arg(ap, uint32_t), 10, 1);
            break;
        case 'x':
            format_uint(emit, arg, va_arg(ap, uint32_t), 16, 1);
            break;
        case 'p':
            format_str(emit, arg, "0x");
            format_uint(emit, arg, va_arg(ap, uint32_t), 16, 8);
            break;
        case '%':
            emit('%', arg);
            break;
        case '\0':
            return;
        default:
            emit('%', arg);
            emit(*fmt, arg);
            break;
        }
    }
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vformat(say, 0, fmt, ap);
    va_end(ap);
}

/* What fits into a string. */
struct text {
    char s[VGA_COLS + 20];
    uint32_t n;
};

static void emit_text(char c, void *arg)
{
    struct text *t = arg;
    if (t->n < sizeof(t->s) - 1)
        t->s[t->n++] = c;
}

void console_alert(const char *fmt, ...)
{
    struct text t;
    va_list ap;
    memset(&t, 0, sizeof(t));
    va_start(ap, fmt);
    vformat(emit_text, &t, fmt, ap);
    va_end(ap);

    if (!fg_raw() && !vga_plain())
        console_plain();        /* or it might not be seen */
    kprintf("\n%s\n", t.s);
    if (holding()) {
        /* The last row is the one that is needed least. The cursor and the
         * colours stay what they were, and nothing scrolls. */
        t.s[VGA_COLS - 1] = '\0';
        at_once = 1;
        kprintf("\x1b" "7\x1b[999;1H\x1b[0m%s\x1b[K\x1b" "8", t.s);
        at_once = 0;
    }
}
