#ifndef USER_LIB_H
#define USER_LIB_H

#include <stddef.h>
#include "syscall.h"
#include "../kernel/utf8.h"     /* the characters that text consists of */

/* A little of what a C library provides, linked into every program. */

#define SECOND 100              /* in ticks, see ticks() and sleep() */

/* Memory. Exhausted memory gives a null pointer, and leaves the old block
 * alone in the case of realloc. Don't call sbrk in a program that uses
 * these (or read_line): they need all of it in one piece. */
void *malloc(size_t size);
void free(void *ptr);
void *realloc(void *ptr, size_t size);
/* Who only keeps some memory because it was free can give it back here: this is
 * called when there isn't enough for a block of this size, and returns 0 if it
 * had nothing to free. It may be in the middle of any malloc or realloc of the
 * program. */
extern int (*out_of_memory)(size_t size);

void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
int memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
char *strchr(const char *s, int c);
char lower(char c);             /* A to Z only; for others see utf8_small */
int same_name(const char *a, const char *b);    /* Notes and NOTES are */

/* %s %c %d %u %x %f %g and %%. A width, as in %8d, puts spaces in front, but
 * not for %c, and counts characters; %.3f and %.3g set the precision.
 * fdprintf(2, ...) reaches the console even when the output is redirected:
 * use it for error messages. */
void printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void fdprintf(int fd, const char *fmt, ...)
    __attribute__((format(printf, 2, 3)));
/* The same into text, cut off if it takes more than size bytes with its
 * NUL. */
void snprintf(char *text, size_t size, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/* The digits of v and a NUL, written so that they stop at end. Returns where
 * they begin. */
char *uint_text(char *end, unsigned v, unsigned base);

/* What %f or %g (kind 'f' or 'g') prints: v rounded to that many decimals
 * or significant digits, at most 80. For math functions, see math.h. */
#define DOUBLE_TEXT 400
void double_text(char text[DOUBLE_TEXT], double v, char kind, int precision);

/* The decimal number at the start of s, such as -1.5e3, and in *end (unless
 * end is null) what follows it: s itself if there is no number. Too big a
 * number gives infinity. */
double strtod(const char *s, const char **end);

/* Copy the first word of args into word (max bytes with the NUL) and
 * return what follows it and any spaces. Quotes on the command line keep a
 * word with spaces together. An empty word means there was none; the
 * result is null if the word doesn't fit. */
const char *next_word(const char *args, char *word, size_t max);

/* Close the standard output, and return the end code for that. If the input
 * couldn't be read to its end, the output isn't complete either: then it is not
 * saved, and the next program in a pipe gets an error, too. The kernel has said
 * what was wrong. */
int end_output(int complete);

/* A whole number, or -1 if the word is anything else. One that is too big
 * loses digits at its end, but is still a hundred million or more. */
int parse_count(const char *word);
int hex_digit(char c);          /* 0 to 15, or -1 */

/* Where the last name in a path begins. */
char *last_name(const char *path);
/* What tells the kind of a file, from the last dot in its name on: ".txt". ""
 * if there is none, as in "Dr. No". */
const char *ending_of(const char *path);
/* Make a name of this that a file here can have, in at most `size` bytes with
 * the NUL: what OctoOS doesn't have in names is replaced or left out. Nothing
 * may be left of it. */
void file_name(char *text, int size);

/* If s begins with this, in small or capital letters, what follows it; else
 * null. `with` has no capitals. */
const char *starts(const char *s, const char *with);

/* Buffered reading from a descriptor. */
struct reader {
    int fd;
    int failed;                 /* it didn't end, but can't be read further */
    int pos, len;
    char buf[512];
};

void reader_init(struct reader *r, int fd);
int read_byte(struct reader *r);        /* -1 at the end, or if it fails */
/* The next line without its newline, to be freed by the caller. Null at
 * the end of the input or when memory runs out. */
char *read_line(struct reader *r);

#endif
