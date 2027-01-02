#include <stdarg.h>
#include "lib.h"

/* ---- memory ------------------------------------------------------------ */

/*
 * First fit over blocks that lie back to back from the first sbrk on, so
 * the next block is always found by adding the size. As each knows how large
 * the one before it is, free() finds that as well, and merges free neighbours
 * at once, however many blocks there are.
 */
struct block {
    size_t size;                /* of the payload, a multiple of 8 */
    unsigned used : 1;
    unsigned before : 31;       /* the size of the block before this one */
};

#define GROW 16384              /* ask the kernel for at least this much */
#define KEEP 65536              /* it isn't worth it to give back less */

static char *heap, *heap_end;

static struct block *next(struct block *b)
{
    return (struct block *)((char *)(b + 1) + b->size);
}

static void set_size(struct block *b, size_t size)
{
    b->size = size;
    if ((char *)next(b) < heap_end)
        next(b)->before = (unsigned)size & 0x7FFFFFFF;
}

/* Cut b down to size, if the rest is worth keeping as its own block. */
static void split(struct block *b, size_t size)
{
    if (b->size < size + sizeof(struct block) + 8)
        return;
    size_t left = b->size - size - sizeof(struct block);
    set_size(b, size);
    next(b)->used = 0;
    set_size(next(b), left);
}

/* With the next one, if that is free. */
static void merge(struct block *b)
{
    if ((char *)next(b) < heap_end && !next(b)->used)
        set_size(b, b->size + sizeof(struct block) + next(b)->size);
}

static void *take(size_t size)
{
    struct block *b = (struct block *)heap, *last = 0;
    for (; (char *)b < heap_end; last = b, b = next(b))
        if (!b->used && b->size >= size)
            goto found;

    /* Just enough to extend a free block at the end, or for a new one;
     * rounded up if there is plenty. */
    size_t need = last && !last->used ? size - last->size
                                      : size + sizeof(struct block);
    size_t more = need < GROW ? GROW : need;
    b = sbrk(more);
    if (b == (void *)-1 && more > need)
        b = sbrk(more = need);
    /* Memory from somewhere else: the program has used sbrk itself. */
    if (b == (void *)-1 || (heap && (char *)b != heap_end))
        return 0;
    if (!heap)
        heap = (char *)b;
    heap_end = (char *)b + more;
    b->used = 0;
    b->before = last ? (unsigned)last->size & 0x7FFFFFFF : 0;
    b->size = more - sizeof(struct block);
    if (last && !last->used) {  /* continue the free block at the end */
        merge(last);
        b = last;
    }
found:
    split(b, size);
    b->used = 1;
    return b + 1;
}

int (*out_of_memory)(size_t size);

void *malloc(size_t size)
{
    void *new;
    if (size == 0 || size > 0x7FFFFFF0)
        return 0;
    size = (size + 7) & ~(size_t)7;
    while (!(new = take(size)) && out_of_memory && out_of_memory(size))
        ;
    return new;
}

/* If there is a lot unused at the end now, it goes back to the kernel: other
 * programs may need it. */
void free(void *ptr)
{
    if (!ptr)
        return;
    struct block *b = (struct block *)ptr - 1, *before;
    b->used = 0;
    merge(b);
    if ((char *)b > heap) {
        before = (struct block *)((char *)b - b->before) - 1;
        if (!before->used)
            merge(b = before);
    }
    if ((char *)next(b) == heap_end && b->size >= KEEP) {
        sbrk((char *)b - heap_end);
        heap_end = (char *)b;
    }
}

void *realloc(void *ptr, size_t size)
{
    if (!ptr)
        return malloc(size);
    if (size == 0 || size > 0x7FFFFFF0)
        return 0;
    size = (size + 7) & ~(size_t)7;

    struct block *b = (struct block *)ptr - 1;
    size_t old = b->size;
    merge(b);                   /* grow in place if possible */
    if (b->size < size && (char *)next(b) == heap_end &&
        sbrk(size - b->size) == heap_end) {
        heap_end += size - b->size;     /* the last one can have more */
        b->size = size;
    }
    if (b->size >= size) {
        split(b, size);
        return ptr;
    }
    void *new = malloc(size);
    if (new) {
        memcpy(new, ptr, old);
        free(ptr);
    } else {
        split(b, old);          /* give back what the merge took */
    }
    return new;
}

/* ---- strings ------------------------------------------------------------- */

void *memcpy(void *dst, const void *src, size_t n)
{
    void *to = dst;
    size_t fours = n / 4, rest = n % 4;
    __asm__ volatile ("rep movsl" : "+D"(to), "+S"(src), "+c"(fours)
                      : : "memory");
    __asm__ volatile ("rep movsb" : "+D"(to), "+S"(src), "+c"(rest)
                      : : "memory");
    return dst;
}

void *memmove(void *dst, const void *src, size_t n)
{
    char *d = dst;
    const char *s = src;
    if (d <= s)
        return memcpy(dst, src, n);
    while (n--)
        d[n] = s[n];
    return dst;
}

void *memset(void *dst, int c, size_t n)
{
    void *to = dst;
    size_t fours = n / 4, rest = n % 4;
    __asm__ volatile ("rep stosl" : "+D"(to), "+c"(fours)
                      : "a"((unsigned char)c * 0x01010101u) : "memory");
    __asm__ volatile ("rep stosb" : "+D"(to), "+c"(rest)
                      : "a"((unsigned char)c) : "memory");
    return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *p = a, *q = b;
    for (; n--; p++, q++)
        if (*p != *q)
            return *p - *q;
    return 0;
}

size_t strlen(const char *s)
{
    size_t n = 0;
    while (s[n])
        n++;
    return n;
}

int strcmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
}

char *strchr(const char *s, int c)
{
    for (; *s != (char)c; s++)
        if (!*s)
            return 0;
    return (char *)s;
}

char lower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

int same_name(const char *a, const char *b)
{
    while (*a && lower(*a) == lower(*b)) {
        a++;
        b++;
    }
    return lower(*a) == lower(*b);
}

/* ---- output ---------------------------------------------------------------- */

struct out {
    int fd;                     /* or -1: it goes to text, which has room */
    char *text;                 /* for so many bytes */
    size_t room;
    int len;
    char buf[128];
};

static void flush(struct out *o)
{
    if (o->fd >= 0 && o->len)
        write(o->fd, o->buf, o->len);
    for (int i = 0; o->fd < 0 && i < o->len && o->room; i++, o->room--)
        *o->text++ = o->buf[i];
    o->len = 0;
}

static void out_char(struct out *o, char c)
{
    if (o->len == sizeof(o->buf))
        flush(o);
    o->buf[o->len++] = c;
}

/* With spaces in front if it is shorter than width. */
static void out_text(struct out *o, const char *s, int width)
{
    for (int n = width ? utf8_count(s) : 0; n < width; n++)
        out_char(o, ' ');
    while (*s)
        out_char(o, *s++);
}

char *uint_text(char *end, unsigned v, unsigned base)
{
    *--end = '\0';
    do {
        *--end = "0123456789abcdef"[v % base];
        v /= base;
    } while (v);
    return end;
}

/* Skip a number in a format and return it. */
static int format_number(const char **fmt)
{
    int n = 0;
    for (; **fmt >= '0' && **fmt <= '9'; ++*fmt)
        if (n < 1000)
            n = n * 10 + (**fmt - '0');
    return n;
}

/* Returns where the text ends, if it doesn't go to a descriptor. */
static char *format(int fd, char *to, size_t room, const char *fmt,
                    va_list ap)
{
    struct out o;
    char text[DOUBLE_TEXT], *end = text + sizeof(text);
    o.fd = fd;
    o.text = to;
    o.room = room;
    o.len = 0;
    for (; *fmt; fmt++) {
        if (*fmt != '%') {
            out_char(&o, *fmt);
            continue;
        }
        fmt++;
        int width = format_number(&fmt), precision = 6;
        if (*fmt == '.') {
            fmt++;
            precision = format_number(&fmt);
        }
        switch (*fmt) {
        case 's':
            out_text(&o, va_arg(ap, const char *), width);
            break;
        case 'c':
            out_char(&o, (char)va_arg(ap, int));
            break;
        case 'd': {
            int v = va_arg(ap, int);
            char *s = uint_text(end, v < 0 ? 0u - (unsigned)v : (unsigned)v,
                                10);
            if (v < 0)
                *--s = '-';
            out_text(&o, s, width);
            break;
        }
        case 'u':
            out_text(&o, uint_text(end, va_arg(ap, unsigned), 10), width);
            break;
        case 'x':
            out_text(&o, uint_text(end, va_arg(ap, unsigned), 16), width);
            break;
        case 'f':
        case 'g':
            double_text(text, va_arg(ap, double), *fmt, precision);
            out_text(&o, text, width);
            break;
        case '\0':
            fmt--;
            break;
        default:
            out_char(&o, *fmt);
        }
    }
    flush(&o);
    return o.text;
}

void printf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    format(1, 0, 0, fmt, ap);
    va_end(ap);
}

void fdprintf(int fd, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    format(fd, 0, 0, fmt, ap);
    va_end(ap);
}

void snprintf(char *text, size_t size, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *end = format(-1, text, size - 1, fmt, ap), *last = end;
    va_end(ap);
    /* If it was cut off in a character, that goes as well. */
    while (last > text && (last[-1] & 0xC0) == 0x80)
        last--;
    if (last > text && utf8_rest((uint8_t)last[-1]) != end - last)
        end = last - 1;
    *end = '\0';
}

/* ---- arguments and input ----------------------------------------------------- */

const char *next_word(const char *args, char *word, size_t max)
{
    size_t n = 0;
    while (*args == ' ')
        args++;
    while (*args && *args != ' ') {
        if (n + 1 >= max)
            return 0;
        word[n++] = *args == QUOTED_SPACE ? ' ' : *args;
        args++;
    }
    word[n] = '\0';
    while (*args == ' ')
        args++;
    return args;
}

int parse_count(const char *s)
{
    int n = 0;
    if (!*s)
        return -1;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return -1;
        if (n < 100000000)
            n = n * 10 + (*s - '0');
    }
    return n;
}

int hex_digit(char c)
{
    c = lower(c);
    return c >= '0' && c <= '9' ? c - '0' :
           c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

const char *starts(const char *s, const char *with)
{
    while (*with)
        if (lower(*s++) != *with++)
            return 0;
    return s;
}

char *last_name(const char *path)
{
    const char *name = path;
    for (; *path; path++)
        if (*path == '/')
            name = path + 1;
    return (char *)name;
}

const char *ending_of(const char *path)
{
    const char *name = last_name(path), *end = name + strlen(name), *dot = end;
    for (const char *s = name; s < end; s++)
        if (*s == '.' && s != name)
            dot = s;
    return strlen(dot) <= 16 && !strchr(dot, ' ') ? dot : end;
}

void file_name(char *text, int size)
{
    int n = 0, length;
    for (const char *s = text; *s; s += length ? length : 1) {
        uint32_t c = 0;
        length = utf8_get(s, 4, &c);
        if (utf8_plain(c) && (c > 0x7F || !strchr("\"*/:<>?\\|", (int)c)))
            n += utf8_put(c, text + n);
        else if (c < 0x300 || c >= 0x370)
            text[n++] = '_';
        /* else it's an accent as a character of its own, as other systems can
         * write them */
    }
    while (n && (text[n - 1] == '.' || text[n - 1] == ' '))
        n--;
    text[n] = '\0';

    /* What is too long keeps its ending. */
    const char *ending = ending_of(text);
    int most = size - 1 - (int)strlen(ending);
    n = (int)(ending - text);
    if (n > most)
        n = most;
    while (n > 0 && (text[n] & 0xC0) == 0x80)
        n--;
    memmove(text + n, ending, strlen(ending) + 1);
}

int end_output(int complete)
{
    if (complete)
        return close(1) < 0;
    discard(1);
    return 1;
}

void reader_init(struct reader *r, int fd)
{
    r->fd = fd;
    r->failed = r->pos = r->len = 0;
}

int read_byte(struct reader *r)
{
    if (r->pos >= r->len) {
        r->pos = 0;
        r->len = read(r->fd, r->buf, sizeof(r->buf));
        if (r->len <= 0) {
            r->failed = r->len < 0;
            r->len = 0;
            return -1;
        }
    }
    return (unsigned char)r->buf[r->pos++];
}

char *read_line(struct reader *r)
{
    int c = read_byte(r);
    if (c < 0)
        return 0;

    size_t len = 0, cap = 64;
    char *line = malloc(cap);
    while (line && c >= 0 && c != '\n') {
        if (len + 1 == cap) {
            char *bigger = realloc(line, cap *= 2);
            if (!bigger)
                free(line);
            line = bigger;
            if (!line)
                break;
        }
        line[len++] = (char)c;
        c = read_byte(r);
    }
    if (line)
        line[len] = '\0';
    return line;
}
