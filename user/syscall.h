#ifndef USER_SYSCALL_H
#define USER_SYSCALL_H

/* OctoOS user-mode syscall wrappers: int 0x80, number in eax,
 * args in ebx/ecx/edx, result in eax. */

static inline int _sys(int n, int a, int b, int c)
{
    int r;
    __asm__ volatile ("int $0x80"
                      : "=a"(r)
                      : "a"(n), "b"(a), "c"(b), "d"(c)
                      : "memory");
    return r;
}

static inline void exit(int code)
{
    _sys(1, code, 0, 0);
    for (;;)
        ;
}

static inline void putc(char c)     { _sys(2, c, 0, 0); }
/* One byte of input, a key without echo; -1 at the end. A letter outside ASCII
 * has 2 or 3 of them, and a key like an arrow is an escape sequence, such as
 * ESC [ A. */
static inline int getc(void)        { return _sys(3, 0, 0, 0); }
static inline void puts(const char *s) { _sys(4, (int)s, 0, 0); }
static inline unsigned ticks(void)  { return (unsigned)_sys(5, 0, 0, 0); }
static inline void yield(void)      { _sys(6, 0, 0, 0); }

/* File I/O. fd 0 is the input and fd 1 the output: the console, unless the
 * shell connected them to a file or a pipe. fd 2 is always the console. */
#define O_RDONLY 0
#define O_WRONLY 1              /* create or truncate */
#define O_APPEND 2              /* create or add to the end */
#define O_TRY    3              /* read, but no message if it isn't there */

/* Returns a descriptor, E_MISSING if there is no file of that name (for
 * O_RDONLY and O_TRY), or -1 for any other problem. The kernel has said what
 * it was. */
#define E_MISSING -2

static inline int open(const char *path, int mode)
{
    return _sys(7, (int)path, mode, 0);
}
/* The file gets what was written to it only here, all at once (or when the
 * program ends, but then it can't know whether that worked). -1 if something
 * has gone wrong, now or in a write() before: the kernel has said what, and
 * the file is as it was. */
static inline int close(int fd) { return _sys(8, fd, 0, 0); }
/* The same without saving it: the file stays as it was. Nobody says anything,
 * unless it's the one that the shell has sent the output to. If it's a pipe,
 * who reads from it gets an error after all that has been written. */
static inline int discard(int fd) { return _sys(44, fd, 0, 0); }
/* The next n bytes of the file as it was when it was opened, whatever others do
 * to it. Less than n means that it ends there, and 0 that there is no more. But
 * -1 is an error, and that can come in the middle of a file: the kernel has
 * said so. */
static inline int read(int fd, void *buf, int n)
{
    return _sys(9, fd, (int)buf, n);
}
static inline int write(int fd, const void *buf, int n)
{
    return _sys(10, fd, (int)buf, n);
}

/* The command line after the program's name. Spaces separate the words of
 * it, but one that was inside quotes is a QUOTED_SPACE instead: next_word
 * in lib.h knows about them. */
#define ARGS_MAX     256        /* the longest there is, with its NUL */
#define QUOTED_SPACE '\x1F'

static inline int getargs(char *buf, int max)
{
    return _sys(11, (int)buf, max, 0);
}

/* Grow the heap; returns the start of the new memory, (void *)-1 if there
 * is no room. A negative number gives that much of it back. */
static inline void *sbrk(int n) { return (void *)_sys(12, n, 0, 0); }

/* Raw console input for full-screen programs: every key at once, no echo.
 * With conmode(1) Ctrl-C is an ordinary key, with conmode(2) it still ends the
 * program. Until conmode(0) the screen is the program's own as well. What
 * others print is shown after that, so put the screen in order first. In the
 * background there is no raw input: conmode returns -1 there, and conmode(0)
 * can be used to find that out. */
static inline int conmode(int raw)  { return _sys(13, raw, 0, 0); }

/* Sleep until ticks() has gone up by n. There are 100 in a second. */
static inline void sleep(unsigned n) { _sys(14, (int)n, 0, 0); }

/* Is there input on fd 0 that read() returns at once, or does some come
 * within n ticks? 1 if so, and at the end of the input; 0 if not; -1 if fd 0
 * is closed. waitkey(0) just looks, waitkey(FOREVER) takes its time. Unless
 * the console is in raw mode, read() returns whole lines, and getc() doesn't
 * get what waitkey() has collected for one. */
#define FOREVER 0xFFFFFFFFu
static inline int waitkey(unsigned n) { return _sys(15, (int)n, 0, 0); }

/* A tone on the PC speaker, from 20 to 20000 Hz, that lasts until the next
 * one, whoever makes that. 0 ends it, and so does the end of the program.
 * Returns -1 if the program runs in the background, where it can't make any,
 * unless it has the screen (see screen.h). */
static inline int tone(unsigned hz) { return _sys(16, (int)hz, 0, 0); }

/* What is in a directory. */
struct dir_entry {              /* also in kernel/fat.h: struct fat_entry */
    char name[256];
    int is_dir;
    unsigned size;
    int year, month, day, hour, minute, second;     /* last changed */
    unsigned start;             /* the place of its contents on the disk, below
                                 * 65536; 0 if it is empty. When the power
                                 * fails in the middle of a move, two names
                                 * can have the same */
};

/* Get the next entry. *pos says where to go on: 0 to start with, then what
 * the last call left there. Returns 1, 0 at the end, or -1. */
static inline int list_dir(const char *path, unsigned *pos,
                           struct dir_entry *e)
{
    return _sys(29, (int)path, (int)pos, (int)e);
}

#endif
