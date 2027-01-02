#include <stdarg.h>
#include <stdint.h>
#include "shell.h"
#include "console.h"
#include "vga.h"
#include "timer.h"
#include "string.h"
#include "keyboard.h"
#include "e820.h"
#include "heap.h"
#include "disk.h"
#include "fat.h"
#include "rtc.h"
#include "file.h"
#include "task.h"
#include "frame.h"
#include "paging.h"
#include "utf8.h"
#include "machine.h"
#include "screen.h"
#include "serial.h"
#include "settings.h"

#define LINE_MAX   256          /* in bytes, with the NUL */
#define HIST_MAX   8
#define MAX_STAGES 6
#define PATH_ARG   LINE_MAX     /* a path is part of a line */

/* ---- line editor ------------------------------------------------------- */

/* Ask the terminal to put ESC [ 200~ and ESC [ 201~ around what is pasted.
 * Only at the prompt: programs don't expect that. */
#define PASTE_ON  "\x1b[?2004h"
#define PASTE_OFF "\x1b[?2004l"

static char history[HIST_MAX][LINE_MAX];
static int hist_len;

static void hist_push(const char *line)
{
    if (hist_len && strcmp(history[hist_len - 1], line) == 0)
        return;
    if (hist_len == HIST_MAX) {
        memmove(history[0], history[1], (HIST_MAX - 1) * LINE_MAX);
        hist_len--;
    }
    memcpy(history[hist_len++], line, strlen(line) + 1);
}

/* The line being edited, in UTF-8. The screen cursor is always at text[cur],
 * except inside the functions below. */
struct edit {
    char *text;
    int len, cur;               /* in bytes, */
    int col;                    /* and the characters before the cursor: */
    int start;                  /* each has a column, from this one on */
    uint32_t others;            /* what others had printed by then */
    const char *bad;            /* why not to run it, or 0 */
};

static int next_char(const struct edit *e, int pos)
{
    return pos + 1 + utf8_rest((uint8_t)e->text[pos]);
}

static int prev_char(const struct edit *e, int pos)
{
    while ((e->text[--pos] & 0xC0) == 0x80)
        ;
    return pos;
}

/*
 * Lines can be longer than the screen is wide. Terminals disagree about
 * what the cursor does at the edge, so wrap before it matters, and never
 * rely on backspace to get back to the line above.
 */
static int at_edge(const struct edit *e)
{
    return (e->start + e->col) % VGA_COLS == 0;
}

/* Show a character of n bytes. */
static void put(struct edit *e, const char *c, int n)
{
    while (n--)
        console_putc(*c++);
    e->col++;
    if (at_edge(e))
        console_wrap();
}

static void back(struct edit *e)
{
    if (at_edge(e))
        kprintf("\x1b[A\x1b[%dC", VGA_COLS - 1);
    else
        console_putc('\b');
    e->col--;
}

static void move_to(struct edit *e, int pos)
{
    while (e->cur > pos) {
        back(e);
        e->cur = prev_char(e, e->cur);
    }
    while (e->cur < pos) {
        int next = next_char(e, e->cur);
        put(e, e->text + e->cur, next - e->cur);
        e->cur = next;
    }
}

/* Put text in place of the n bytes before the cursor. */
static void change(struct edit *e, int n, const char *text, int len)
{
    int old_end = e->col;       /* the column where the line ends */
    for (int i = e->cur; i < e->len; i = next_char(e, i))
        old_end++;
    move_to(e, e->cur - n);
    int pos = e->cur;
    e->len += len - n;
    memmove(e->text + pos + len, e->text + pos + n,
            (uint32_t)(e->len - pos - len));
    memcpy(e->text + pos, text, (uint32_t)len);
    move_to(e, e->len);
    int end = e->col;
    while (e->col < old_end)
        put(e, " ", 1);
    while (e->col > end)
        back(e);
    move_to(e, pos + len);
}

/* Remove the n bytes before the cursor. */
static void delete_back(struct edit *e, int n)
{
    change(e, n, "", 0);
    if (n)
        e->bad = 0;             /* they have seen what is there */
}

/* Insert one character of n bytes. */
static void insert(struct edit *e, const char *c, int n)
{
    if (e->len + n > LINE_MAX - 1)
        e->bad = "line too long";
    else
        change(e, 0, c, n);
}

static void replace(struct edit *e, const char *text)
{
    move_to(e, e->len);
    delete_back(e, e->len);
    while (*text) {
        int n = 1 + utf8_rest((uint8_t)*text);
        insert(e, text, n);
        text += n;
    }
}

/* What is typed is not in UTF-8, or no plain character: show something in
 * its place, and don't run the line. */
static void refuse(struct edit *e, const char *why)
{
    insert(e, "?", 1);
    if (!e->bad)
        e->bad = why;
}

/* Take a byte that isn't ASCII. The character is inserted when all of it has
 * come. Returns 0 if c is a key that comes too early for that. */
static int take_part(struct edit *e, char *part, int *have, int c)
{
    static const char not_utf8[] = "what was typed is not in UTF-8";
    uint32_t code;
    if (*have && (c < 0x80 || c >= 0xC0)) {
        *have = 0;
        refuse(e, not_utf8);
        return take_part(e, part, have, c);
    }
    if (c < 0x80 || c > 0xFF)
        return 0;
    part[(*have)++] = (char)c;
    if (*have <= utf8_rest((uint8_t)part[0]))
        return 1;
    if (!utf8_get(part, (uint32_t)*have, &code))
        refuse(e, not_utf8);
    else if (!utf8_plain(code))
        refuse(e, "emoji and some other characters can't be typed here");
    else
        insert(e, part, *have);
    *have = 0;
    return 1;
}

/* A file or a web page may have left the console black on black, without a
 * cursor, or on the second screen, which would take along what is said. */
static void repair_screen(void)
{
    if (!vga_plain())
        console_plain();
}

/* A long one is wrapped here and not by the terminal, like the line. */
static void show_prompt(struct edit *e)
{
    const char *const parts[] = { "octo:", fat_cwd(), "> " };
    repair_screen();
    if (vga_wrapped())          /* a wider terminal is in another column */
        console_putc('\n');
    for (int i = 0; i < 3; i++) {
        for (const char *s = parts[i]; *s; s++) {
            console_putc(*s);
            if (vga_column() == VGA_COLS && !vga_partial())
                console_wrap();
        }
    }
    console_puts(PASTE_ON);
    e->start = vga_column();
    e->cur = e->col = 0;
    e->others = console_others();
}

/* Show the line again, below whatever is on the screen. */
static void show_again(struct edit *e, int cur)
{
    repair_screen();
    if (vga_column())
        console_putc('\n');
    show_prompt(e);
    move_to(e, e->len);
    move_to(e, cur);
}

/* Has a program in the background printed something? Then the cursor isn't
 * where we have left it. */
static int disturbed(const struct edit *e)
{
    return e->others != console_others();
}

/* Go below the line. PASTE_OFF has to come before the newline, or it would
 * be part of a command's output. At the edge of the screen the newline is
 * out already: then the last character is written once more. */
static void end_line(struct edit *e)
{
    move_to(e, e->len);
    if (e->len && at_edge(e))
        move_to(e, prev_char(e, e->len));
    console_puts(PASTE_OFF);
    if (e->cur < e->len) {
        move_to(e, e->len);
        vga_goes_on(0);
    } else {
        console_putc('\n');
    }
}

/* The Tab key: see below. */
static int complete(struct edit *e, int again);

enum { KEY_UP = 256, KEY_DOWN, KEY_RIGHT, KEY_LEFT, KEY_HOME, KEY_END,
       KEY_DELETE, KEY_OTHER };

static int pasting;             /* between ESC [ 200~ and ESC [ 201~ */

static int idle;                /* a key will be the first one of a line */

int shell_is_idle(void)
{
    return idle;
}

/* Read a key, turning escape sequences into KEY_ codes. */
static int read_key(void)
{
    uint32_t start = timer_ticks();
    int c = console_getc();
    idle = 0;
    if (timer_ticks() - start > TIMER_HZ)
        pasting = 0;            /* its end must have been lost */
    if (c != 27)
        return c;
    while (c == 27)
        c = console_getc();
    if (c != '[' && c != 'O')
        return c;               /* that was just the Esc key */

    int param = 0;
    while ((c = console_getc()) < '@') {
        if (c < ' ')
            return c;           /* cut short: Enter must still work */
        param = (c >= '0' && c <= '9') ? param * 10 + (c - '0') : 0;
    }
    switch (c) {
    case 'A': return KEY_UP;
    case 'B': return KEY_DOWN;
    case 'C': return KEY_RIGHT;
    case 'D': return KEY_LEFT;
    case 'H': return KEY_HOME;
    case 'F': return KEY_END;
    case '~':
        if (param == 200 || param == 201)
            pasting = param == 200;
        return param == 1 ? KEY_HOME : param == 3 ? KEY_DELETE :
               param == 4 ? KEY_END : KEY_OTHER;
    }
    return KEY_OTHER;
}

static void read_line(char *buf)
{
    struct edit e = { .text = buf };
    int browse = hist_len;      /* hist_len: the line being typed, */
    static char draft[LINE_MAX];        /* kept here while browsing */
    const char *draft_bad = 0;
    int undecided = 0;          /* has the last key, a Tab, left a choice? */
    char part[4];               /* a character that is still coming */
    int have = 0;

    show_prompt(&e);
    console_gap();

    /* A paste can go on over several commands, but a program may have
     * taken the end of it. */
    if (pasting && !console_waiting(PASTE_TICKS))
        pasting = 0;

    for (;;) {
        idle = !e.len && !have;
        int c = read_key(), again = undecided;
        undecided = 0;
        if (disturbed(&e) || c == CTRL('l'))
            show_again(&e, e.cur);
        if (console_gap())
            e.bad = "some input was lost";
        if (take_part(&e, part, &have, c))
            continue;
        switch (c) {
        case KEY_UP:
        case KEY_DOWN:
            if (c == KEY_UP ? browse == 0 : browse == hist_len)
                break;
            if (browse == hist_len) {
                memcpy(draft, buf, (uint32_t)e.len);
                draft[e.len] = '\0';
                draft_bad = e.bad;
            }
            browse += c == KEY_UP ? -1 : 1;
            replace(&e, browse < hist_len ? history[browse] : draft);
            if (browse == hist_len)
                e.bad = draft_bad;
            break;
        case KEY_LEFT:
            if (e.cur > 0)
                move_to(&e, prev_char(&e, e.cur));
            break;
        case KEY_RIGHT:
            if (e.cur < e.len)
                move_to(&e, next_char(&e, e.cur));
            break;
        case KEY_HOME:
        case CTRL('a'):
            move_to(&e, 0);
            break;
        case KEY_END:
        case CTRL('e'):
            move_to(&e, e.len);
            break;
        case '\b':
        case 0x7F:
            if (e.cur > 0)
                delete_back(&e, e.cur - prev_char(&e, e.cur));
            break;
        case KEY_DELETE:
            if (e.cur < e.len) {
                int n = next_char(&e, e.cur) - e.cur;
                move_to(&e, e.cur + n);
                delete_back(&e, n);
            }
            break;
        case CTRL('u'):
            replace(&e, "");
            break;
        case '\t':
            /* Not every terminal marks a paste, but nobody types as fast,
             * not even while something else was running. After a Tab that
             * was typed, so was this one. */
            if (pasting || (!again && console_waiting(PASTE_TICKS) &&
                            !console_pause())) {
                insert(&e, " ", 1);
                break;
            }
            undecided = complete(&e, again);
            if (undecided >= 0)
                break;
            /* It was Ctrl-C that ended the search. */
            /* fall through */
        case CTRL('c'):
            move_to(&e, e.len);
            console_puts("^C" PASTE_OFF "\n");
            buf[0] = '\0';
            return;
        case '\r':
        case '\n':
            end_line(&e);
            buf[e.len] = '\0';
            if (e.bad) {        /* half a command could do damage */
                kprintf("%s: not run\n", e.bad);
                buf[0] = '\0';
            } else if (e.len > 0)
                hist_push(buf);
            return;
        default:
            if (c >= ' ' && c <= '~') {
                char ascii = (char)c;
                insert(&e, &ascii, 1);
            }
        }
    }
}

/* ---- scripts ------------------------------------------------------------- */

#define SCRIPTS_MAX 8           /* one can run another, but not forever */

/* The scripts that are running, the innermost one last. The next line comes
 * from that one, so "do" has nothing more to do than to add its file here,
 * and nesting takes no room on the stack. */
static struct script {
    char name[PATH_ARG];
    char *text;                 /* kmalloc'd */
    uint32_t size, pos;
    int line;                   /* the number of the last one taken */
} scripts[SCRIPTS_MAX];
static int nscripts;

/* About the line that was run last. Both end a script. A command that only
 * failed doesn't: it has said why, and mkdir, for example, may well fail. */
static int wrong;               /* it makes no sense, or can't be started */
static int interrupted;         /* by Ctrl-C */

static void cmd_do(char *args)
{
    struct script *s = &scripts[nscripts];
    wrong = 1;
    if (nscripts == SCRIPTS_MAX) {
        kprintf("%s: too many scripts in each other (at most %d)\n", args,
                SCRIPTS_MAX);
        return;
    }
    s->text = fat_read_file(args, &s->size);
    if (!s->text)
        return;
    memcpy(s->name, args, strlen(args) + 1);
    s->pos = (uint32_t)utf8_mark(s->text, s->size);
    s->line = 0;
    nscripts++;
    wrong = 0;
}

/* End all scripts, and say where. */
static void stop_scripts(void)
{
    while (nscripts) {
        struct script *s = &scripts[--nscripts];
        kprintf("%s: stopped at line %d\n", s->name, s->line);
        kfree(s->text);
    }
}

/* Take the next line of the innermost script. Returns 0 if there is none to
 * run now, because that script or all of them have come to their end. */
static int script_line(char *buf)
{
    struct script *s = &scripts[nscripts - 1];
    const char *bad = 0;
    int n = 0;

    if (s->pos == s->size) {
        kfree(s->text);
        nscripts--;
        return 0;
    }
    s->line++;
    if (console_interrupted()) {
        console_puts("^C\n");
        interrupted = 1;
        stop_scripts();
        return 0;
    }

    while (s->pos < s->size) {
        char c = s->text[s->pos++];
        if (c == '\n')
            break;
        if (c == '\r' && (s->pos == s->size || s->text[s->pos] == '\n'))
            continue;
        if (c == '\t')
            c = ' ';            /* as in what is pasted */
        if ((uint8_t)c < ' ' || c == 0x7F)
            bad = "this is not text";
        else if (n == LINE_MAX - 1)
            bad = "line too long";
        else
            buf[n++] = c;
    }
    buf[n] = '\0';
    for (int i = 0, len; i < n && !bad; i += len) {
        uint32_t code;
        len = utf8_get(buf + i, (uint32_t)(n - i), &code);
        if (!len)
            bad = "this is not in UTF-8";
    }

    while (*buf == ' ')
        buf++;
    if (bad && *buf != '#') {
        kprintf("%s: not run\n", bad);
        stop_scripts();
        return 0;
    }
    return 1;
}

/* ---- the start ----------------------------------------------------------- */

/* The desktop starts when /startup is done, unless that did it. */
static int windows_wanted;

/* 0 if that makes no sense. */
static int use_setting(int which, const char *word)
{
    int value = setting_value(which, word);
    if (which == SET_KEYBOARD)
        return keyboard_set(word) == 0;
    if (value < 0)
        return which == SETTINGS;
    if (which == SET_WINDOWS)
        windows_wanted = value;
    else
        machine_setting(which, value);
    return 1;
}

/* See settings.h. */
static void load_settings(void)
{
    char path[] = SETTINGS_PATH, word[SETTING_SIZE];
    uint32_t size;
    int found = fat_find_file(path, &size), line = 0;
    if (found < 0)
        kprintf("read error: %s\n", path);
    if (found <= 0)
        return;
    if (size > SETTINGS_MAX) {
        kprintf("%s: too long, not used\n", path);
        return;
    }
    char *text = fat_read_file(path, &size);
    if (!text) {                /* it has said why */
        kprintf("%s: not used\n", path);
        return;
    }
    for (int pos = utf8_mark(text, size); pos < (int)size; ) {
        line++;
        if (!use_setting(settings_line(text, (int)size, &pos, word), word))
            kprintf("%s: line %d makes no sense\n", path, line);
    }
    kfree(text);
}

/* Run /startup if there is one, before the first prompt, and then perhaps the
 * desktop. If that does harm, there has to be a way around it. Any key will
 * do: on a PS/2 keyboard one can be held down while the machine starts, and it
 * repeats. */
static void run_startup(void)
{
    char path[] = "/startup";
    const char *say = "Running /startup. Any key now skips it, "
                      "Ctrl-C stops it.\n";
    int found = fat_is_file(path);
    if (found < 0)
        kprintf("read error: %s\n", path);
    if (found <= 0 && !windows_wanted)
        return;
    if (windows_wanted)
        say = found > 0 ? "Running /startup, then the windows. Any key now "
                          "skips both, Ctrl-C stops it.\n"
                        : "Starting the windows. Any key now keeps the text "
                          "screen.\n";
    console_puts(say);
    if (console_waiting(TIMER_HZ)) {
        console_puts("Skipped.\n");
        windows_wanted = 0;
        /* Until it is released: it repeats, first after half a second. */
        while (console_waiting(TIMER_HZ * 7 / 10))
            console_getc();
        return;
    }
    if (found > 0)
        cmd_do(path);
}

/* ---- helpers for commands ------------------------------------------------ */

/* Where the running command's output goes: the console, a file or a pipe.
 * Error messages use kprintf and always reach the console. */
static struct file *out;
static int out_failed;          /* nobody wants the output any more */

int shell_is_writing(void)
{
    /* If it is asleep, it waits for others: in fg, or if a pipe is full. */
    return !file_is_console(out) && task_table()->state == TASK_READY;
}

static void emit_out(char c, void *arg)
{
    (void)arg;
    if (!out_failed && file_write(out, &c, 1) < 0)
        out_failed = 1;
}

static void outf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vformat(emit_out, 0, fmt, ap);
    va_end(ap);
}

/* Commands with a lot to say ask this from time to time. */
static int stopped(void)
{
    if (!console_partial())     /* the rest of a character comes first */
        task_yield();           /* a killed reader has to run to exit */
    if (console_interrupted()) {
        console_puts("^C\n");
        interrupted = 1;
        return 1;
    }
    return out_failed;
}

/* Split off the first word; returns the rest of the line (or ""). */
static char *split_args(char *line)
{
    while (*line && *line != ' ')
        line++;
    if (*line) {
        *line++ = '\0';
        while (*line == ' ')
            line++;
    }
    return line;
}

/* Like split_args, but the first word can begin with a quote: 'my file', or
 * 'my dir'/file. */
static char *split_quoted(char *line)
{
    char quote = *line;
    char *end = quote == '"' || quote == '\'' ? strchr(line + 1, quote) : 0;
    if (!end)
        return split_args(line);
    memmove(end, end + 1, strlen(end));         /* take the quotes out */
    memmove(line, line + 1, strlen(line));
    return split_args(end - 1);
}

/* Turn the spaces that were in quotes back into ordinary ones. */
static void plain_spaces(char *s)
{
    for (; *s; s++)
        if (*s == QUOTED_SPACE)
            *s = ' ';
}

/* The arguments make no sense. */
static void usage(const char *s)
{
    kprintf("usage: %s\n", s);
    wrong = 1;
}

static int parse_hex(const char *s, uint32_t *out)
{
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
        s += 2;
    if (!*s)
        return -1;
    uint32_t v = 0;
    for (; *s; s++) {
        char c = *s;
        uint32_t d;
        if (c >= '0' && c <= '9')
            d = (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f')
            d = (uint32_t)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            d = (uint32_t)(c - 'A' + 10);
        else
            return -1;
        if (v >> 28)
            return -1;          /* more than 32 bits */
        v = (v << 4) | d;
    }
    *out = v;
    return 0;
}

static int parse_dec(const char *s, uint32_t *out)
{
    if (!*s)
        return -1;
    uint32_t v = 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        uint32_t d = (uint32_t)(*s - '0');
        if (v > (0xFFFFFFFF - d) / 10)
            return -1;
        v = v * 10 + d;
    }
    *out = v;
    return 0;
}

/* ---- built-in commands --------------------------------------------------- */

static void print_hex_digits(uint32_t v, int digits)
{
    while (digits--)
        outf("%x", (v >> (digits * 4)) & 0xF);
}

static void cmd_about(char *args)
{
    (void)args;
    outf("OctoOS " VERSION " -- a tiny operating system for x86\n"
         "Boot sector -> 32-bit protected mode -> flat C kernel.\n"
         "A console on the VGA and COM1, and a black-and-white desktop.\n");
}

static void cmd_echo(char *args)
{
    outf("%s\n", args);
}

static void cmd_clear(char *args)
{
    (void)args;
    console_plain();            /* also after what vga.c doesn't know */
    console_puts("\x1b[2J\x1b[H");
}

/* Two digits and what comes after them. */
static void out_two(int v, const char *after)
{
    outf("%d%d%s", v / 10, v % 10, after);
}

static void out_time(const struct datetime *t)
{
    out_two(t->year / 100, "");
    out_two(t->year % 100, "-");
    out_two(t->month, "-");
    out_two(t->day, " ");
    out_two(t->hour, ":");
    out_two(t->minute, ":");
    out_two(t->second, "");
}

static void cmd_date(char *args)
{
    struct datetime t;

    if (*args) {
        console_puts("The clock is put right in the windows, with System > "
                     "Settings, or for the next\nstart by a line such as "
                     "'clock +2:00' in " SETTINGS_PATH ".\n");
        wrong = 1;
        return;
    }
    if (rtc_read(&t) < 0) {
        console_puts("this machine's clock is not set, or it has none\n");
        return;
    }
    out_time(&t);
    outf("\n");
}

static void cmd_ls(char *args)
{
    struct fat_entry e;
    uint32_t pos = 0;
    int times = strncmp(args, "-l", 2) == 0 && (!args[2] || args[2] == ' ');
    if (times)
        args = split_args(args);
    plain_spaces(args);
    int r;
    while ((r = fat_list(args, &pos, &e)) > 0 && !stopped()) {
        if (times && datetime_ok(&e.modified))
            out_time(&e.modified);
        else if (times)         /* some systems don't write one */
            outf("----------         ");
        if (times)
            outf("  ");
        if (e.is_dir)
            outf("%s  <DIR>\n", e.name);
        else
            outf("%s  %u bytes\n", e.name, e.size);
    }
    if (r < 0)
        file_discard(out, INCOMPLETE);
}

static void cmd_cat(char *args)
{
    char buf[512];
    int n = -1;
    struct file *f = file_open(args, O_RDONLY);
    while (f && (n = file_read(f, buf, sizeof(buf))) > 0 && !stopped())
        if (file_write(out, buf, (uint32_t)n) < 0)
            break;
    if (n < 0)                  /* it has said so, but half a copy is none */
        file_discard(out, INCOMPLETE);
    if (f)
        file_close(f);
}

/* write takes the rest of the line literally, quotes and all. */
static void cmd_write(char *args)
{
    char *text = split_quoted(args);
    if (!*args || !*text) {
        usage("write <file> <text>");
        return;
    }
    plain_spaces(args);
    plain_spaces(text);
    uint32_t len = strlen(text);
    text[len] = '\n';           /* reuse the line buffer's NUL slot */
    if (fat_write_file(args, text, len + 1) == 0)
        console_puts("ok\n");
}

static void cmd_rm(char *args)
{
    fat_rm(args, 0);
}

static void cmd_mv(char *args)
{
    char *to = split_args(args);
    if (!*to || strchr(to, ' ')) {
        usage("mv <from> <to>   (a name with spaces needs quotes)");
        return;
    }
    plain_spaces(args);
    plain_spaces(to);
    fat_rename(args, to, 1);
}

static void cmd_mkdir(char *args)
{
    if (strchr(args, ' ')) {    /* or "mkdir a b" would make one "a b" */
        usage("mkdir <dir>   (a name with spaces needs quotes)");
        return;
    }
    plain_spaces(args);
    fat_mkdir(args);
}

static void cmd_cd(char *args)
{
    fat_cd(*args ? args : "/");
}

static void cmd_ps(char *args)
{
    static const char *const states[] = {
        [TASK_READY] = "ready  ", [TASK_BLOCKED] = "blocked",
        [TASK_ZOMBIE] = "exited ",
    };
    struct task *tasks = task_table();

    (void)args;
    outf("pid  state    name\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state != TASK_FREE)
            outf("%d    %s  %s%s\n", t->pid, states[t->state], t->name,
                 t == task_current() ? " *" : "");
    }
    outf("free frames: %u (%u KiB)\n",
         frame_free_count(), frame_free_count() * 4);
}

/* Find a running program by the pid in args. */
static struct task *find_task(const char *args)
{
    uint32_t pid;
    struct task *t = 0;
    if (parse_dec(args, &pid) == 0)
        t = task_by_pid((int)pid);
    if (!t || t->state == TASK_ZOMBIE)
        kprintf("no such process: %s\n", args);
    else if (t == task_current())
        console_puts("that is the shell\n");
    else if (!t->pgdir)
        console_puts("that is a part of the kernel\n");
    else
        return t;
    return 0;
}

static void cmd_kill(char *args)
{
    struct task *t = find_task(args);
    if (t) {
        task_kill(t, KILL_USER);
        task_wait(t);           /* the main loop reports and reaps it */
    }
}

static void reap_job(int job)
{
    struct task *tasks = task_table();
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_FREE || tasks[i].job != job)
            continue;
        task_wait(&tasks[i]);
        task_reap(&tasks[i]);
    }
}

/* Wait for every process of a job with the console in its hands. */
static void wait_job(int job)
{
    struct task *tasks = task_table();
    struct task *last = 0;

    console_set_fg(job);
    for (int i = 0; i < MAX_TASKS; i++)
        if (tasks[i].state != TASK_FREE && tasks[i].job == job)
            task_wait(&tasks[i]);
    console_set_fg(0);

    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state != TASK_ZOMBIE || t->job != job)
            continue;
        if (t->killed == KILL_USER)
            interrupted = 1;
        if (!last || t->pid > last->pid)
            last = t;
    }
    int failed = last && last->exit_code && !last->killed;
    if (interrupted || failed)
        repair_screen();
    if (interrupted) {
        console_puts("^C\n");
    } else if (failed) {
        if (nscripts)
            kprintf("%s line %d: ", scripts[nscripts - 1].name,
                    scripts[nscripts - 1].line);
        kprintf("exit code %d\n", last->exit_code);
    }
    reap_job(job);
}

static void cmd_fg(char *args)
{
    struct task *tasks = task_table();
    struct task *t = 0;

    if (*args) {
        t = find_task(args);
        if (!t)
            return;
        if (screen_has(t)) {    /* the console would only show it itself */
            console_puts("that one has the screen already\n");
            return;
        }
    } else {
        for (int i = 1; i < MAX_TASKS; i++)     /* the newest one */
            if (tasks[i].pgdir && !screen_has(&tasks[i]) &&
                (tasks[i].state == TASK_READY ||
                 tasks[i].state == TASK_BLOCKED) &&
                (!t || tasks[i].pid > t->pid))
                t = &tasks[i];
        if (!t) {
            console_puts("no background program\n");
            return;
        }
    }
    wait_job(t->job);
}

static void cmd_history(char *args)
{
    (void)args;
    for (int i = 0; i < hist_len; i++)
        outf("%d  %s\n", i + 1, history[i]);
}

static void print_hex64(uint64_t v)
{
    print_hex_digits((uint32_t)(v >> 32), 8);
    print_hex_digits((uint32_t)v, 8);
}

static void cmd_mem(char *args)
{
    uint32_t n = E820_COUNT;
    uint64_t usable = 0;

    (void)args;
    if (n == 0 || n > 64) {
        console_puts("no E820 map available\n");
        return;
    }

    outf("base              length            type\n");
    for (uint32_t i = 0; i < n; i++) {
        volatile struct e820_entry *e = &E820_MAP[i];
        print_hex64(e->base);
        outf("  ");
        print_hex64(e->length);
        outf("  %u%s\n", e->type, e->type == 1 ? " (usable)" : "");
        if (e->type == 1)
            usable += e->length;
    }
    outf("usable: %u KiB\n", (uint32_t)(usable / 1024));
}

static void cmd_heap(char *args)
{
    struct heap_stats st;

    (void)args;
    heap_get_stats(&st);
    if (!st.total) {
        console_puts("heap not initialized\n");
        return;
    }
    outf("total: %u KiB, used: %u bytes, free: %u KiB\n",
         st.total / 1024, st.used, st.free / 1024);
    outf("blocks: %u, largest free: %u KiB\n",
         st.blocks, st.largest_free / 1024);
}

static void cmd_disk(char *args)
{
    (void)args;
    if (!disk_sectors()) {
        console_puts("no drive detected\n");
        return;
    }
    outf("model: %s\n", disk_model());
    outf("sectors: %u (%u MiB)\n", disk_sectors(), disk_sectors() / 2048);
}

static void cmd_uptime(char *args)
{
    uint32_t t = timer_ticks();

    (void)args;
    outf("up %u.%u%u s (%u ticks @ %u Hz)\n",
         t / TIMER_HZ, (t % TIMER_HZ) / 10, t % 10, t, TIMER_HZ);
}

static void cmd_peek(char *args)
{
    char *len_arg = split_args(args);
    uint32_t addr, len = 64;

    if (parse_hex(args, &addr) < 0 ||
        (*len_arg && parse_dec(len_arg, &len) < 0)) {
        usage("peek <hex> [len]");
        return;
    }
    if (len > 4096)
        len = 4096;
    if (!paging_kernel_ok(addr, len)) {
        console_puts("not mapped\n");
        return;
    }

    const volatile uint8_t *p = (const volatile uint8_t *)addr;
    for (uint32_t off = 0; off < len && !stopped(); off += 16) {
        outf("%p  ", addr + off);
        for (uint32_t i = off; i < off + 16; i++) {
            if (i < len) {
                print_hex_digits(p[i], 2);
                outf(" ");
            } else {
                outf("   ");
            }
        }
        outf(" |");
        for (uint32_t i = off; i < off + 16 && i < len; i++) {
            uint8_t b = p[i];
            outf("%c", (b >= ' ' && b <= '~') ? b : '.');
        }
        outf("|\n");
    }
}

static void cmd_color(char *args)
{
    char *bg_arg = split_args(args);
    uint32_t fg, bg;

    if (parse_dec(args, &fg) < 0 || parse_dec(bg_arg, &bg) < 0 ||
        fg > 15 || bg > 15) {
        usage("color <fg> <bg>   (0 to 15)");
        return;
    }
    vga_set_color((uint8_t)fg, (uint8_t)bg);
    console_puts("color set\n");
}

static void cmd_keys(char *args)
{
    const char *name, *country;
    int used;
    if (*args && keyboard_set(args) < 0) {
        kprintf("no such keyboard layout: %s (see 'keys')\n", args);
        return;
    }
    for (int i = 0; (name = keyboard_layout(i, &country, &used)); i++) {
        if (*args && !used)
            continue;           /* say only what it is now */
        outf("%s%s", *args ? "" : used ? "* " : "  ", name);
        for (uint32_t n = strlen(name); n < 9; n++)
            outf(" ");
        outf("%s\n", country);
    }
}

/* Something in the windows would be lost: see screen_unsaved. This line says
 * so, or the one before has. */
static int warns, warned;

static void end(const char *name, int how)
{
    int unsaved = screen_unsaved(-1);
    if (!unsaved || unsaved == warned) {
        machine_power(how);
        return;
    }
    kprintf("Something in the windows isn't saved, or a program runs there. "
            "Save it first, or\ntype '%s' once more to lose it.\n", name);
    warns = unsaved;
    wrong = 1;
}

static void cmd_reboot(char *args)
{
    (void)args;
    end("reboot", POWER_RESTART);
}

static void cmd_shutdown(char *args)
{
    (void)args;
    end("shutdown", POWER_OFF);
}

static void cmd_desktop(char *args);
static void cmd_help(char *args);

static const struct command {
    const char *name;
    void (*fn)(char *args);
    int min_args;               /* 1: refuses to run without arguments */
    const char *usage;
    const char *help;
} commands[] = {
    { "help",     cmd_help,     0, "",               "show this list" },
    { "about",    cmd_about,    0, "",               "about OctoOS" },
    { "echo",     cmd_echo,     0, "<text>",         "print text" },
    { "clear",    cmd_clear,    0, "",               "clear the screen" },
    { "ls",       cmd_ls,       0, "[-l] [path]",
      "list a directory, with -l also the times" },
    { "cat",      cmd_cat,      1, "<file>",         "print a file" },
    { "write",    cmd_write,    1, "<file> <text>",  "write text to a file" },
    { "rm",       cmd_rm,       1, "<path>",
      "remove a file or empty directory" },
    { "mv",       cmd_mv,       1, "<from> <to>",
      "rename or move a file or directory" },
    { "mkdir",    cmd_mkdir,    1, "<dir>",          "create a directory" },
    { "cd",       cmd_cd,       0, "[dir]",          "change directory" },
    { "do",       cmd_do,       1, "<file>",
      "run the lines of a file as commands" },
    { "ps",       cmd_ps,       0, "",               "list processes" },
    { "kill",     cmd_kill,     1, "<pid>",          "stop a process" },
    { "fg",       cmd_fg,       0, "[pid]",
      "bring a background program to the front" },
    { "history",  cmd_history,  0, "",               "show command history" },
    { "mem",      cmd_mem,      0, "",               "BIOS E820 memory map" },
    { "heap",     cmd_heap,     0, "",               "kernel heap statistics" },
    { "disk",     cmd_disk,     0, "",               "disk model and size" },
    { "date",     cmd_date,     0, "",               "date and time" },
    { "uptime",   cmd_uptime,   0, "",               "time since boot" },
    { "peek",     cmd_peek,     1, "<hex> [len]",
      "hex dump of physical memory" },
    { "color",    cmd_color,    1, "<fg> <bg>",      "set text color (0-15)" },
    { "keys",     cmd_keys,     0, "[layout]",
      "show or change the keyboard layout" },
    { "desktop",  cmd_desktop,  0, "",               "windows and a mouse" },
    { "reboot",   cmd_reboot,   0, "",               "reboot the machine" },
    { "shutdown", cmd_shutdown, 0, "",
      "power off (QEMU/Bochs/VirtualBox)" },
};

#define NCOMMANDS (sizeof(commands) / sizeof(commands[0]))

static const struct command *find_command(const char *name)
{
    for (uint32_t i = 0; i < NCOMMANDS; i++)
        if (strcmp(commands[i].name, name) == 0)
            return &commands[i];
    return 0;
}

static void help_for(const struct command *c)
{
    outf("  %s %s", c->name, c->usage);
    for (uint32_t n = strlen(c->name) + strlen(c->usage); n < 22; n++)
        outf(" ");
    outf("%s\n", c->help);
}

static void cmd_help(char *args)
{
    const struct command *one = find_command(args);
    if (one) {
        help_for(one);
        return;
    }
    outf("'desktop' starts windows and a mouse. All built-in commands:\n");
    for (uint32_t i = 0; i < NCOMMANDS; i++) {
        const struct command *c = &commands[i];
        if (*c->usage)
            help_for(c);
    }
    outf("  run <file> [args]      run a program, whatever its name is\n"
         "These need no arguments:\n ");
    for (uint32_t i = 0; i < NCOMMANDS; i++)
        if (!*commands[i].usage)
            outf(" %s", commands[i].name);
    outf("\n"
         "Anything else runs a program: /bin/<name>.elf, or a path.\n"
         "  such as: edit basic more grep sort cp calc snake blocks ping "
         "fetch serve\n"
         "  a | b   < in   > out   >> out   'quoted | text'   "
         "& at the end: background\n"
         "Tab completes a name. Ctrl-C stops the running program.\n");
}

static void run_builtin(const struct command *c, char *args)
{
    if (c->fn != cmd_mv && c->fn != cmd_mkdir && c->fn != cmd_ls &&
        c->fn != cmd_write)     /* they need to know */
        plain_spaces(args);
    if (c->min_args && !*args) {
        kprintf("usage: %s %s\n", c->name, c->usage);
        wrong = 1;
    } else {
        c->fn(args);
    }
}

/* ---- command lines ------------------------------------------------------- */

struct stage {
    char *name;                 /* as typed, for messages and ps */
    char *args;
    const struct command *builtin;      /* or 0 for a program: */
    char path[PATH_ARG + 9];            /* "/bin/" and ".elf" fit too */
};

struct pipeline {
    struct stage stage[MAX_STAGES];
    int count;
    char in[PATH_ARG], out[PATH_ARG];   /* "" for none */
    int append;
    int background;
};

/* Is s at an & that ends the line? */
static int at_background(const char *s)
{
    if (*s++ != '&')
        return 0;
    while (*s == ' ')
        s++;
    return !*s;
}

/* Copy one word, honouring a quote at its start: 'my dir'/file is one word,
 * as it is for parse(). Returns where it ends, 0 on error. */
static const char *take_word(const char *s, char *word)
{
    int n = 0;
    while (*s == ' ')
        s++;
    char quote = (*s == '"' || *s == '\'') ? *s++ : 0;
    for (; *s && (quote || (!strchr(" |<>", *s) && !at_background(s))); s++) {
        if (*s == quote) {
            quote = 0;
            continue;
        }
        if (n == PATH_ARG - 1)
            return 0;
        word[n++] = *s;
    }
    word[n] = '\0';
    return n && !quote ? s : 0;
}

static int syntax_error(const char *what)
{
    kprintf("syntax error: %s\n", what);
    return -1;
}

/*
 * Split a line into pipeline stages, editing it in place: operators and
 * quotes disappear, and each stage becomes two strings, name and args. In
 * these a space that was in quotes is a QUOTED_SPACE, so that it doesn't
 * separate words. A quote only counts at the start of a word, so that
 * "don't" needs no quoting. Returns -1 with a message if the line makes no
 * sense.
 */
static int parse(char *line, struct pipeline *p)
{
    const char *r = line;       /* read here, */
    char *w = line;             /* write here; w never overtakes r */

    memset(p, 0, sizeof(*p));
    for (;;) {
        struct stage *s = &p->stage[p->count];
        char *keep = w;         /* end of quoted text: no trimming that */
        int word_start = 1;

        s->name = w;
        while (*r && *r != '|' && !at_background(r)) {
            char c = *r;
            if (c == '<' || c == '>') {
                int append = c == '>' && r[1] == '>';
                char *file = c == '<' ? p->in : p->out;
                if (*file || (c == '<' && p->count))
                    return syntax_error(c == '<' ? "unexpected <"
                                                 : "unexpected >");
                r = take_word(r + 1 + append, file);
                if (!r)
                    return syntax_error(c == '<' ? "bad file name after <"
                                                 : "bad file name after >");
                p->append |= append;
                word_start = 1;
            } else if (c == ' ') {
                r++;
                word_start = 1;
                if (!s->args && w > s->name) {
                    *w++ = '\0';        /* that was the name */
                    s->args = keep = w;
                } else if (s->args && w > s->args) {
                    *w++ = ' ';
                }
            } else if (word_start && (c == '"' || c == '\'')) {
                for (r++; *r && *r != c; r++)
                    *w++ = *r == ' ' ? QUOTED_SPACE : *r;
                if (!*r++)
                    return syntax_error("missing quote");
                keep = w;
                word_start = 0;
            } else {
                *w++ = c;
                r++;
                word_start = 0;
            }
        }

        while (w > keep && w[-1] == ' ')
            w--;
        char end = *r;          /* w may be about to overwrite it */
        r += end != '\0';
        *w++ = '\0';
        if (!s->args)
            s->args = w - 1;
        if (!*s->name)
            return syntax_error("missing command");
        p->count++;
        p->background = end == '&';
        if (end != '|')
            return 0;
        if (p->out[0])
            return syntax_error("> only works on the last command");
        if (p->count == MAX_STAGES) {
            kprintf("too many commands (at most %d)\n", MAX_STAGES);
            return -1;
        }
    }
}

/* Can this be the name of a program in /bin? */
static int is_program_name(const char *name)
{
    return !strchr(name, '/') && !strchr(name, '.');
}

/* Decide what a stage runs. A plain name means /bin/<name>.elf. That comes
 * before a file here, or "sort x > sort" would be the last sort. */
static int look_up(struct stage *s)
{
    int run = strcmp(s->name, "run") == 0;      /* "run x" insists on a file */
    if (run) {
        s->name = s->args;
        s->args = split_args(s->name);
        if (!*s->name) {
            console_puts("usage: run <file> [args] [&]\n");
            return -1;
        }
    } else if ((s->builtin = find_command(s->name))) {
        return 0;
    }

    int found, failed = 0;
    uint32_t len = strlen(s->name);
    plain_spaces(s->name);
    if (is_program_name(s->name)) {
        memcpy(s->path, "/bin/", 5);
        memcpy(s->path + 5, s->name, len);
        memcpy(s->path + 5 + len, ".elf", 5);
        if ((found = fat_is_file(s->path)) > 0)
            return 0;
        failed = found < 0;
    }
    memcpy(s->path, s->name, len + 1);
    if ((found = fat_is_file(s->path)) > 0)
        return 0;
    failed |= found < 0;
    if (failed)
        kprintf("read error: %s\n", s->name);
    else if (run)
        kprintf("no such file: %s\n", s->name);
    else
        kprintf("unknown command: %s (try 'help')\n", s->name);
    return -1;
}

static int spawn(const struct stage *s, struct file *in, struct file *to,
                 int job)
{
    uint32_t size;
    void *image = fat_read_file(s->path, &size);
    if (!image)
        return -1;
    if (size < 4 || memcmp(image, "\x7f" "ELF", 4) != 0) {
        /* A text has no byte that is 0, and can also be a script. */
        uint32_t n = 0, most = size < 512 ? size : 512;
        while (n < most && ((char *)image)[n])
            n++;
        kprintf(n < most ? "%s is not a program\n" : "%s is not a program. "
                "To read it: more \"%s\"\nTo run it as a script: do \"%s\"\n",
                s->path, s->path, s->path);
        kfree(image);
        return -1;
    }
    int pid = task_spawn_user(s->name, image, size, s->args, in, to, job);
    kfree(image);
    return pid;
}

/* The desktop is a program like others, but it's always in the background,
 * and the shell doesn't talk about it if all is well. */
static int desktop_pid;

static void reap_zombies(void);

static void cmd_desktop(char *args)
{
    static struct stage s = { .name = "desktop", .path = "/bin/desktop.elf" };
    windows_wanted = 0;         /* one try is enough, whoever makes it */
    reap_zombies();             /* it may have ended just now */
    int found = fat_is_file(s.path);
    /* It may be there, but not have the screen yet. */
    const char *problem = screen_problem();
    if (task_by_pid(desktop_pid)) {
        console_puts("the desktop is running already\n");
        return;
    }
    if (problem) {
        kprintf("the desktop can't start: %s\n", problem);
        return;
    }
    if (found <= 0) {
        kprintf("%s: %s\n", found ? "read error" : "no such file", s.path);
        wrong = 1;
        return;
    }
    s.args = args;
    desktop_pid = spawn(&s, file_console(), file_console(), 0);
    if (desktop_pid < 0) {      /* it has said why, but not for what */
        kprintf("%s: not started\n", s.path);
        wrong = 1;
        return;
    }
    /* It works in no directory, or this one couldn't be moved or removed
     * for as long as it runs. */
    struct task *t = task_by_pid(desktop_pid);
    fat_release(&t->cwd_hold);
    memcpy(t->cwd, "/", 2);
    task_resched = 1;
    /* At the serial port there is nothing else to be seen of it. */
    for (const char *c = "The windows are on the computer's own screen, "
                         "not here.\n"; *c; c++)
        serial_putc(*c);
}

/* Has Ctrl-C ended programs of this job? */
static int job_stopped(int job)
{
    struct task *tasks = task_table();
    for (int i = 0; i < MAX_TASKS; i++)
        if (job && tasks[i].state != TASK_FREE && tasks[i].job == job &&
            tasks[i].killed == KILL_USER)
            return 1;
    return 0;
}

static void run_pipeline(struct pipeline *p)
{
    for (int i = 0; i < p->count; i++) {
        if (look_up(&p->stage[i]) < 0)
            return;
        if (p->stage[i].builtin && (i > 0 || p->in[0])) {
            kprintf("%s does not read any input\n", p->stage[i].name);
            return;
        }
        if (p->stage[i].builtin && p->stage[i].builtin->fn == cmd_fg &&
            p->count > 1) {     /* it would wait for its own reader */
            console_puts("fg can't be part of a pipeline\n");
            return;
        }
        /* Its lines run later, one by one, and are the shell's own. */
        if (p->stage[i].builtin && p->stage[i].builtin->fn == cmd_do &&
            (p->count > 1 || p->out[0] || p->background)) {
            console_puts("do can't be used with | > or &, but the lines of "
                         "the script can\n");
            return;
        }
    }

    struct file *in = p->in[0] ? file_open(p->in, O_RDONLY)
                               : file_ref(file_console());
    if (!in)
        return;
    struct file *dest = p->out[0]
        ? file_open(p->out, p->append ? O_APPEND : O_WRONLY)
        : file_ref(file_console());
    if (!dest) {
        file_close(in);
        wrong = disk_writable();        /* or it's not the line's fault */
        return;
    }

    /*
     * Start the programs from left to right. None of them runs before the
     * shell sleeps, so a built-in at the front can go last; its output
     * end stays open in builtin_out until then.
     */
    struct file *builtin_out = 0;
    int job = 0, pid = 0;
    for (int i = 0; i < p->count; i++) {
        struct file *to = dest, *next_in = 0;
        if (i < p->count - 1 && file_pipe(&next_in, &to) < 0) {
            console_puts("out of memory\n");
            pid = -1;
            next_in = to = 0;
        } else if (p->stage[i].builtin) {
            builtin_out = file_ref(to);
        } else {
            pid = spawn(&p->stage[i], in, to, job);
            if (!job && pid > 0)
                job = pid;
        }
        file_close(in);
        if (to && to != dest)
            file_close(to);
        in = next_in;
        if (pid < 0)
            break;
    }
    if (in)
        file_close(in);

    wrong = pid < 0;
    if (pid < 0) {              /* undo what was started */
        if (builtin_out)
            file_close(builtin_out);
        file_discard(dest, ""); /* nothing ran, so change nothing */
        if (job) {
            task_kill_job(job);
            reap_job(job);
            job = 0;
        }
    } else if (builtin_out) {
        /* If the readers need Ctrl-C, it should reach them. */
        console_set_fg(job);
        out = builtin_out;
        out_failed = 0;
        run_builtin(p->stage[0].builtin, p->stage[0].args);
        if (wrong)
            file_discard(out, "");
        out = file_console();
        if (p->background)
            console_set_fg(0);  /* else wait_job goes on */
        if (job_stopped(job))
            p->background = 0;  /* there is nothing left of it */
        file_close(builtin_out);
    }
    file_close(dest);

    if (!job)
        return;
    if (p->background) {
        kprintf("[%d] %s\n", pid, p->stage[p->count - 1].name);
        task_resched = 1;       /* let it run before the next line */
    } else {
        wait_job(job);
    }
}

/* ---- Tab completion ------------------------------------------------------ */

#define LIST_ROWS 16            /* leaves room for a long line below it */

/* What a word is, going by the words before it. */
enum role {
    COMMAND,
    PIPED,                      /* a command after |, but not a built-in */
    RUN,                        /* a program after run */
    FILE_NAME,
    DIR_NAME,
    FREE_TEXT,                  /* after write <file> */
};

struct word {
    enum role role;
    int start;                  /* where it begins in the line */
    char quote;                 /* the quote it begins with, or 0 */
    int writes;                 /* on a line for write | < > & mean nothing */
    char text[LINE_MAX];        /* without quotes: a directory, if any, */
    char *name;                 /* and here the beginning of a name in it */
};

/* The names that the word could become. */
static struct {
    int count;
    char first[sizeof(((struct fat_entry *)0)->name)];
    int is_dir;                 /* the first one */
    int same;                   /* how much of it the others share */
    char list[LIST_ROWS * VGA_COLS * 3];    /* as many as fit in these rows, */
    int listed, used, longest;  /* one after another; longest: in columns */
} found;

/* How many bytes at the start are the same, apart from the case of letters:
 * a capital one has as many bytes as a small one. */
static int same_start(const char *a, const char *b)
{
    int n = 0;
    for (;;) {
        uint32_t c, d;
        int len = utf8_get(a + n, 4, &c);
        if (!a[n] || !len || utf8_get(b + n, 4, &d) != len ||
            utf8_small(c) != utf8_small(d))
            return n;
        n += len;
    }
}

/* The role of the word that comes after this one. */
static enum role next_role(const struct word *w)
{
    if (w->role >= FILE_NAME)
        return w->writes ? FREE_TEXT : w->role;
    if (w->role == RUN)
        return FILE_NAME;
    if (strcmp(w->text, "run") == 0)
        return RUN;
    const struct command *c = find_command(w->text);
    return c && (c->fn == cmd_cd || c->fn == cmd_ls || c->fn == cmd_mkdir)
        ? DIR_NAME : FILE_NAME;
}

/* Find the word before the cursor, reading the line like parse() does. */
static void find_word(const char *line, int cur, struct word *w)
{
    enum role next = COMMAND;   /* of a word that isn't the file for < or > */
    int i = 0;

    while (line[i] == ' ')
        i++;
    w->writes = strncmp(line + i, "write ", 6) == 0;
    w->role = COMMAND;
    for (i = 0;;) {
        while (i < cur && line[i] == ' ')
            i++;
        w->start = i;
        char quote = 0;
        if (i < cur && (line[i] == '"' || line[i] == '\''))
            quote = line[i++];
        w->quote = quote;
        int n = 0;
        for (; i < cur && (quote || !strchr(w->writes ? " " : " |<>",
                                            line[i])); i++) {
            if (line[i] == quote)
                quote = 0;
            else
                w->text[n++] = line[i];
        }
        w->text[n] = '\0';
        if (i == cur)
            break;

        /* This one ends before the cursor. */
        if (n && w->role == next)
            next = next_role(w);
        w->role = next;
        if (line[i] == '|')
            w->role = next = PIPED;
        else if (line[i] != ' ')
            w->role = FILE_NAME;
        i++;
    }

    w->name = w->text;
    for (char *s = w->text; *s; s++)
        if (*s == '/')
            w->name = s + 1;
}

/* The quote that a path has to be typed in, 0 if it needs none, or -1 if
 * that can't be done because it has both in it. */
static int quote_for(const struct word *w, const char *path)
{
    char quote = w->quote;
    if (!quote && (*path == '"' || *path == '\''))
        quote = '\'';
    for (const char *s = path; *s && !quote; s++)
        if (strchr(" |<>&", *s))
            quote = '\'';
    if (!quote)
        return 0;
    if (strchr(path, quote))
        quote = quote == '"' ? '\'' : '"';
    return strchr(path, quote) ? -1 : quote;
}

/* Copy the word's directory and n characters of a name. -1 if that is more
 * than a command line can hold. */
static int make_path(const struct word *w, const char *name, int n, char *path)
{
    int dir_len = (int)(w->name - w->text);
    if (dir_len + n >= PATH_ARG)
        return -1;
    memcpy(path, w->text, (uint32_t)dir_len);
    memcpy(path + dir_len, name, (uint32_t)n);
    path[dir_len + n] = '\0';
    return 0;
}

/* Add a name to those found if it fits what has been typed. */
static void offer(const struct word *w, const char *name, int is_dir)
{
    static char path[PATH_ARG];
    int n = (int)strlen(name);

    /* In a damaged directory there can be files without a name. */
    if (!n || same_start(name, w->name) < (int)strlen(w->name) ||
        make_path(w, name, n, path) < 0 || quote_for(w, path) < 0)
        return;

    if (!found.count++) {
        memcpy(found.first, name, (uint32_t)n + 1);
        found.is_dir = is_dir;
        found.same = n;
    }
    int same = same_start(name, found.first);
    if (same < found.same)
        found.same = same;

    if (found.listed == found.count - 1 &&
        found.used + n + 2 <= (int)sizeof(found.list)) {
        char *s = found.list + found.used;
        memcpy(s, name, (uint32_t)n);
        if (is_dir)
            s[n++] = '/';
        s[n] = '\0';
        found.used += n + 1;
        found.listed++;
        if (utf8_count(s) > found.longest)
            found.longest = utf8_count(s);
    }
}

/* Turn the name of a file in /bin into that of a command. Returns 0 if it
 * isn't one. */
static int to_command(struct fat_entry *e)
{
    int n = (int)strlen(e->name) - 4;
    if (e->is_dir || n <= 0 || same_start(e->name + n, ".elf") < 4)
        return 0;
    e->name[n] = '\0';
    uint32_t c;
    int len;
    for (char *s = e->name; (len = utf8_get(s, 4, &c)) && c; s += len)
        utf8_put(utf8_small(c), s);
    return is_program_name(e->name);
}

static void offer_builtins(const struct word *w)
{
    for (uint32_t i = 0; w->role == COMMAND && i < NCOMMANDS; i++)
        offer(w, commands[i].name, 0);
    if (w->role != RUN)
        offer(w, "run", 0);
}

/* Offer what is in a directory. Returns 0, or -1 if it can't be read to its
 * end: then what looks like the only match may not be. 1 after Ctrl-C. */
static int offer_files(const struct word *w, const char *dir, int commands)
{
    static struct fat_entry e;
    uint32_t pos = 0;
    int r;

    if (strcmp(w->name, "..") == 0)
        offer(w, "..", 1);
    for (;;) {
        console_mute(1);
        r = fat_list(dir, &pos, &e);
        console_mute(0);
        if (r <= 0 || console_interrupted())
            return r;
        task_yield();

        if (commands) {
            if (!to_command(&e) ||
                (w->role != RUN &&
                 (find_command(e.name) || strcmp(e.name, "run") == 0)))
                continue;       /* no program, or a built-in hides it */
        } else if (strcmp(e.name, ".") == 0 || strcmp(e.name, "..") == 0 ||
                   (w->role == DIR_NAME && !e.is_dir)) {
            continue;
        }
        offer(w, e.name, e.is_dir);
    }
}

/* List what was found below the line, and show the line again. */
static void show_choices(struct edit *e)
{
    int width = found.longest + 2;
    int per_row = width <= VGA_COLS ? VGA_COLS / width : 1;
    int cur = e->cur, shown = 0, rows = 0;
    const char *s = found.list;

    end_line(e);
    while (shown < found.listed) {
        int n = utf8_count(s);
        if (shown % per_row == 0) {
            rows += (n + VGA_COLS - 1) / VGA_COLS;
            if (rows > LIST_ROWS)
                break;
        }
        console_puts(s);
        s += strlen(s) + 1;
        if (++shown % per_row == 0 || shown == found.listed)
            console_putc('\n');
        else
            for (; n < width; n++)
                console_putc(' ');
    }
    if (found.count > shown)
        kprintf("and %d more\n", found.count - shown);

    show_again(e, cur);
}

/*
 * Complete the word before the cursor as far as there is only one way to go
 * on. Returns whether there are several after that, or -1 after Ctrl-C. If
 * the next key is Tab too, again is set: then they are listed if nothing can
 * be added.
 */
static int complete(struct edit *e, int again)
{
    static struct word w;
    static char path[PATH_ARG], text[PATH_ARG + 4];

    e->text[e->len] = '\0';
    find_word(e->text, e->cur, &w);
    if (w.role == FREE_TEXT)
        return 0;

    int commands = w.role <= RUN && w.name == w.text && *w.text != '.';
    memset(&found, 0, sizeof(found));
    if (make_path(&w, "", 0, path) < 0)
        return 0;
    int r = offer_files(&w, commands ? "/bin" : path, commands);
    if (disturbed(e))
        show_again(e, e->cur);
    if (r > 0)
        return -1;
    if (r < 0)
        memset(&found, 0, sizeof(found));
    if (commands)
        offer_builtins(&w);
    if (!found.count)
        return 0;
    if (found.count > 1 && found.same == (int)strlen(w.name)) {
        if (again)
            show_choices(e);
        return 1;
    }

    /* Put the word together again from its real name. A directory gets its
     * / after the quotes: the line can be run now, or typed on. */
    make_path(&w, found.first, found.same, path);
    char quote = (char)quote_for(&w, path);
    int len = 0, end = e->cur;
    if (quote)
        text[len++] = quote;
    for (const char *s = path; *s; s++)
        text[len++] = *s;
    if (found.count == 1) {
        int i = len;
        if (quote)
            text[len++] = quote;
        text[len++] = found.is_dir ? '/' : ' ';
        for (; i < len; i++)
            if (end < e->len && (e->text[end] == text[i] ||
                                 (text[i] == quote && e->text[end] == w.quote)))
                end++;          /* that is there already */
    }
    /* It can go on with the other kind of quotes. Then the one after the
     * cursor changes too, and stays after it. */
    int closing = found.count > 1 && quote != w.quote && w.quote &&
                  end < e->len && e->text[end] == w.quote;
    if (closing) {
        text[len++] = quote;
        end++;
    }

    int room = LINE_MAX - 1 - (e->len - (end - w.start));
    if (len > room && text[len - 1] == ' ')
        len--;
    if (len <= room) {
        move_to(e, end);
        change(e, end - w.start, text, len);
        move_to(e, e->cur - closing);
    }
    return found.count > 1;
}

/* Reap finished background tasks (the foreground path reaps its own). */
static void reap_zombies(void)
{
    struct task *tasks = task_table();
    for (int i = 0; i < MAX_TASKS; i++) {
        struct task *t = &tasks[i];
        if (t->state != TASK_ZOMBIE)
            continue;
        repair_screen();
        if (t->pid == desktop_pid && !t->killed && !t->exit_code)
            ;
        else if (t->killed)
            kprintf("[%d] %s killed\n", t->pid, t->name);
        else
            kprintf("[%d] %s exited (%d)\n", t->pid, t->name, t->exit_code);
        task_reap(t);
    }
}

static void run_line(char *line)
{
    static struct pipeline pipeline;

    while (*line == ' ')
        line++;
    wrong = interrupted = 0;
    if (!*line || *line == '#')
        return;
    warned = warns;
    warns = 0;
    if (strncmp(line, "write ", 6) == 0) {
        cmd_write(split_args(line));
        return;
    }
    wrong = 1;                  /* unless run_pipeline can start it */
    if (parse(line, &pipeline) == 0)
        run_pipeline(&pipeline);
}

void shell_run(void)
{
    char line[LINE_MAX];

    out = file_console();
    load_settings();
    run_startup();
    for (;;) {
        /* A script, or lines that are waiting, must not keep the others from
         * running. No longer than they need, though: with schedule() each
         * line would cost whole turns of a program that computes. */
        task_yield();
        reap_zombies();
        if (interrupted)
            windows_wanted = 0; /* somebody wants the prompt */
        if (windows_wanted && !nscripts) {
            *line = '\0';
            cmd_desktop(line);
        }
        if (!nscripts)
            read_line(line);
        else if (!script_line(line))
            continue;
        run_line(line);
        if (wrong || interrupted)
            stop_scripts();
    }
}
