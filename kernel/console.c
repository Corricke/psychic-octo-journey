#include "console.h"
#include "vga.h"
#include "serial.h"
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

static int muted;
static uint32_t printed;        /* characters, a running total */

/* The line being typed for a program, or the rest of one still to be
 * read. It belongs to whoever is in the foreground and not to a reader,
 * as there can be several and each can be killed at any point. */
static char line[1024];        /* fewer rows than the screen has */
static uint32_t line_len, line_pos;
static int line_done;
static uint32_t shown;          /* its characters right before the cursor */
static enum { TEXT, GOT_ESC, IN_CSI, SKIP_ONE } line_esc;

void console_init(void)
{
    vga_init();
    serial_init();
}

void console_putc(char c)
{
    if (muted)
        return;
    printed++;
    vga_putc(c);
    serial_putc(c);
}

void console_mute(int on)
{
    muted = on;
}

void console_puts(const char *s)
{
    while (*s)
        console_putc(*s++);
}

/* Has a program in the foreground asked for raw input? */
static int fg_raw(void)
{
    struct task *tasks = task_table();
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state != TASK_FREE && tasks[i].raw &&
            tasks[i].job == fg_job)
            return 1;
    return 0;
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

int console_room(void)
{
    /* What there is no room for can wait. But if the program in front
     * hasn't made any for a second, it may never do so: then keep looking
     * at what comes in, as it might be Ctrl-C. The time that a slow disk
     * took doesn't count: nobody can run then. But if that goes on for ten
     * seconds, Ctrl-C matters more, as it's how to stop such a program. */
    if (nearly_full() && fg_job &&
        ((int32_t)(timer_own() - full_own) > TIMER_HZ ||
         timer_ticks() - full_since > 10 * TIMER_HZ))
        return INBUF_SIZE;
    return (int)(INBUF_SIZE - (in_head - in_tail));
}

void console_input(char c)
{
    /* If the job has just ended by itself, this is for the shell, which may
     * be running a script. */
    if (fg_job && (c == KEY_QUIT || (c == CTRL('c') && !fg_raw())) &&
        task_kill_job(fg_job)) {
        in_tail = in_head;      /* typed ahead for the dying job */
        lost = 0;
        return;
    }

    if (in_head - in_tail == INBUF_SIZE) {
        lost = 1;
        return;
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
    if (c == 27) {
        line_esc = GOT_ESC;
        return;
    }
    if (c >= ' ' && line_esc != TEXT) {
        if (line_esc == GOT_ESC && (c == '[' || c == 'O')) {
            line_esc = c == '[' ? IN_CSI : SKIP_ONE;
            return;
        }
        if (line_esc != GOT_ESC) {
            if (line_esc == SKIP_ONE || c >= '@')
                line_esc = TEXT;
            return;
        }
    }
    line_esc = TEXT;            /* that was just the Esc key */

    if (c == '\r' || c == '\n') {
        line[line_len++] = '\n';        /* always fits: see below */
        line_done = 1;
        if (line_len == 1 || vga_column())      /* not after a full row */
            console_putc('\n');
    } else if (c == CTRL('d')) {
        line_done = 1;          /* hand over what there is, maybe nothing */
    } else if (c == '\b' || c == 0x7F) {
        if (line_len) {
            line_len -= last_char();
            if (vga_column())
                console_puts("\b \b");
            else if (shown)
                console_puts("\x1b[A\x1b[79C\x1b[K");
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
            console_putc('\n');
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
        if (sounding)           /* its job isn't in front any more */
            timer_tone(0);
        sounding = 0;
        line_reset();
        task_wakeup(&fg_job);
        serial_irq();           /* see console_room: this may change it */
        /* Ctrl-C typed while the program was still being loaded. */
        if (job && (take_until(KEY_QUIT) ||
                    (!fg_raw() && take_until(CTRL('c')))))
            task_kill_job(job);
    }
    irq_restore(flags);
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

int console_set_raw(int on)
{
    struct task *t = task_current();
    if (t->job != fg_job)
        return -1;
    t->raw = on;
    return 0;
}

int console_tone(uint32_t hz)
{
    struct task *t = task_current();
    if (t->job != fg_job || (hz && (hz < TONE_MIN || hz > TONE_MAX)))
        return -1;
    timer_tone(hz);
    sounding = hz ? t : 0;
    return 0;
}

void console_release(struct task *t)
{
    if (t == sounding)
        console_tone(0);
    if (t->raw) {
        /* Plain text, a visible cursor, no marks around a paste. */
        console_puts("\x1b[0m\x1b[?25h\x1b[?2004l");
        if (vga_other())
            console_puts("\x1b[?1049l");
    }
    t->raw = 0;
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

static void emit_console(char c, void *arg)
{
    (void)arg;
    console_putc(c);
}

void kprintf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vformat(emit_console, 0, fmt, ap);
    va_end(ap);
}
