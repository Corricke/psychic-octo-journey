#include "console.h"
#include "vga.h"
#include "serial.h"
#include "string.h"
#include "io.h"
#include "task.h"

#define INBUF_SIZE 4096         /* room for a good-sized paste */
#define KEY_QUIT   CTRL('\\')

static volatile char inbuf[INBUF_SIZE];
static volatile uint32_t in_head, in_tail;      /* running totals */

static volatile int fg_job;
static volatile int raw_pid;    /* task that set raw mode, 0 if cooked */

/* The line being typed, or the rest of it still to be read. */
static char line[256];
static uint32_t line_len, line_pos;

void console_init(void)
{
    vga_init();
    serial_init();
}

void console_putc(char c)
{
    vga_putc(c);
    serial_putc(c);
}

void console_puts(const char *s)
{
    while (*s)
        console_putc(*s++);
}

void console_input(char c)
{
    if (fg_job && (c == KEY_QUIT || (c == CTRL('c') && !raw_pid))) {
        in_tail = in_head;      /* typed ahead for the dying job */
        task_kill_job(fg_job);
        return;
    }

    if (in_head - in_tail == INBUF_SIZE)
        return;                 /* buffer full, drop */
    inbuf[in_head % INBUF_SIZE] = c;
    in_head++;
    task_wakeup(inbuf);
}

void console_set_fg(int job)
{
    uint32_t flags = irq_save();
    if (job != fg_job) {
        fg_job = job;
        line_len = line_pos = 0;
        task_wakeup(&fg_job);
    }
    irq_restore(flags);
}

int console_getc(void)
{
    int c = -1;
    uint32_t flags = irq_save();
    for (;;) {
        int mine = task_current()->job == fg_job;
        if (mine && in_head != in_tail) {
            c = (uint8_t)inbuf[in_tail % INBUF_SIZE];
            in_tail++;
            break;
        }
        if (task_sleep(mine ? (const volatile void *)inbuf : &fg_job) < 0)
            break;
    }
    irq_restore(flags);
    return c;
}

/* Collect a line in line[], echoing. Returns -1 if killed. */
static int edit_line(void)
{
    int esc = 0;                /* 1 after ESC, 2 inside ESC [ ... */

    line_len = line_pos = 0;
    for (;;) {
        int c = console_getc();
        if (c < 0)
            return -1;
        if (c == 27) {          /* no cursor movement here: skip keys */
            esc = 1;
        } else if (esc && c >= ' ') {
            esc = (esc == 1 && c == '[') || (esc == 2 && c < '@') ? 2 : 0;
        } else if (c == '\r' || c == '\n') {
            line[line_len++] = '\n';
            console_putc('\n');
            return 0;
        } else if (c == CTRL('d')) {
            return 0;           /* hand over what there is, maybe nothing */
        } else if (c == '\b' || c == 0x7F) {
            if (line_len) {
                line_len--;
                console_puts("\b \b");
            }
        } else if ((c >= ' ' || c == '\t') && line_len < sizeof(line) - 1) {
            line[line_len++] = (char)c;
            console_putc((char)c);
        }
    }
}

int console_read(char *dst, uint32_t n)
{
    uint32_t got = 0;
    if (n == 0)
        return 0;

    if (raw_pid) {
        int c = console_getc();
        if (c < 0)
            return -1;
        dst[got++] = (char)c;
        while (got < n && in_tail != in_head) {
            dst[got++] = inbuf[in_tail % INBUF_SIZE];
            in_tail++;
        }
        return (int)got;
    }

    if (line_pos == line_len && edit_line() < 0)
        return -1;
    while (got < n && line_pos < line_len)
        dst[got++] = line[line_pos++];
    return (int)got;
}

int console_set_raw(int on)
{
    struct task *t = task_current();
    if (t->job != fg_job)
        return -1;
    raw_pid = on ? t->pid : 0;
    return 0;
}

void console_release(int pid)
{
    if (raw_pid != pid)
        return;
    raw_pid = 0;
    console_puts("\x1b[0m\x1b[?25h");    /* plain text, visible cursor */
}

int console_interrupted(void)
{
    int hit = 0;
    uint32_t flags = irq_save();
    for (uint32_t i = in_tail; i != in_head; i++) {
        if (inbuf[i % INBUF_SIZE] == CTRL('c')) {
            in_tail = i + 1;
            hit = 1;
        }
    }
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
