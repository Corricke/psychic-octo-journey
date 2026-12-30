#ifndef CONSOLE_H
#define CONSOLE_H

#include <stdarg.h>
#include <stdint.h>

/*
 * The console multiplexes output to the VGA text buffer and COM1, which
 * both understand the usual ANSI escapes (see vga.c for which), and
 * draws input from a single ring buffer fed by the keyboard and serial
 * RX interrupt handlers.
 */

/*
 * Special keys arrive as the escape sequences a terminal sends, from the
 * PS/2 driver too: ESC [ A/B/C/D for the arrows, ESC [ H and F for Home
 * and End, ESC [ 3~ 5~ 6~ for Delete, Page Up and Page Down.
 */

#define CTRL(c) ((c) & 0x1F)

struct task;

void console_init(void);
void console_putc(char c);      /* for what programs print, and echo */
void console_wrap(void);        /* a newline within a line, in a full row */
/* These are for what the kernel says. A program that has the screen as a
 * picture gets it from there: see screen_message. */
void console_puts(const char *s);
void kprintf(const char *fmt, ...);

/*
 * While a program in the foreground has asked for raw input, the screen is
 * its own: what all others print, and what the kernel says on their behalf,
 * is held back until that is over. The last 4 KiB are kept.
 */

/* Is a character or an escape sequence of the current task still incomplete?
 * Then the others should wait with theirs. */
int console_partial(void);

/* How many characters has anybody but the shell printed so far? */
uint32_t console_others(void);

/* The first screen, plain text, a visible cursor, no marks around a paste. */
void console_plain(void);

/* One line about a program that has crashed: not held back. */
void console_alert(const char *fmt, ...);

/* The kernel can't go on. Nothing is held back any more. */
void console_panic(void);

/* Drop all output, to try something without its error messages. Not while
 * other tasks can run: theirs would be lost too. */
void console_mute(int on);

/* kprintf's formatting (%s %c %d %u %x %p) to any destination. */
typedef void (*emit_fn)(char c, void *arg);
void vformat(emit_fn emit, void *arg, const char *fmt, va_list ap);

void console_input(char c);     /* called from IRQ handlers */
int console_room(void);         /* how many bytes does it want right now? */
#define SPARE_ROOM 64           /* if it is less than that, ask to wait */
/* Type for the user. Returns how many of these bytes there was room for: no
 * character is cut in two. */
int console_type(const char *text, int n);
void console_forget(void);      /* what is typed and hasn't been read yet */

/* Does the shell wait at its prompt, with nothing typed so far? */
int console_idle(void);
/* The program in the foreground, the last one of a pipeline, or "". Its name
 * is that of the file. */
const char *console_front(void);

/*
 * Input belongs to the foreground job (0 is the shell). Any other task
 * that asks for input sleeps until it is in the foreground. Ctrl-C kills
 * the foreground job, unless one of its programs has asked for that key, too;
 * Ctrl-\ always does.
 */
void console_set_fg(int job);

/* One raw byte; blocks. -1 if the task has been killed. */
int console_getc(void);

/* Was input lost just before a key taken since the last call? */
int console_gap(void);

/* Is there input to take, or does some come within so many ticks? */
int console_waiting(uint32_t ticks);

#define PASTE_TICKS 3           /* more input within this time is a paste */

/* Did the key that is waiting come later than that after the one before? */
int console_pause(void);

/* Up to n bytes. Normally a line at a time, with echo and backspace, and
 * 0 for end of input after Ctrl-D; in raw mode, whatever has arrived. */
int console_read(char *dst, uint32_t n);

/* Would that return at once, or does it come to that within so many ticks?
 * -1 if the task has been killed. */
int console_ready(uint32_t ticks);

/* Raw mode for the calling task, which must be in the foreground: for
 * full-screen programs. 0 ends it. Returns 0 on success. */
#define RAW_ALL  1              /* every key, */
#define RAW_KEYS 2              /* or all but Ctrl-C, which ends the program */
int console_set_raw(int raw);
/* A tone for the calling task, which must be in the foreground or have the
 * screen, until somebody asks for another one. Silence (0 Hz) only ends its
 * own. Returns 0 on success. */
int console_tone(uint32_t hz);
/* Without the sound, all tones are silent, and no program notices. Less than
 * 0 changes nothing. Is it on now? */
int console_sound(int on);
void console_release(struct task *t);   /* it is about to exit */

/* For the shell's own long-running commands: has Ctrl-C been typed? If so,
 * forgets it along with any input before it. While a job has the console,
 * Ctrl-C is for the job. */
int console_interrupted(void);

#endif
