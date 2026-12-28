#include "file.h"
#include "fat.h"
#include "heap.h"
#include "console.h"
#include "string.h"
#include "task.h"
#include "timer.h"
#include "io.h"

#define FILE_MAX   (1024u * 1024)       /* largest file a program can write */
#define PIPE_SIZE  4096u

enum file_type { F_CONSOLE, F_READ, F_WRITE, F_PIPE_RD, F_PIPE_WR,
                 F_SOCKET };

struct pipe {
    uint32_t head, tail;                /* running totals; head - tail used */
    int readers, writers;               /* ends still open */
    uint8_t data[PIPE_SIZE];
};

struct file {
    enum file_type type;
    int refs;
    struct pipe *pipe;
    const struct socket_ops *ops;
    void *socket;
    uint8_t *buf;
    uint32_t size;                      /* valid bytes in buf */
    uint32_t cap;                       /* allocated bytes in buf */
    uint32_t pos;                       /* read cursor */
    int append;
    const char *no_save;                /* why not to save it, or 0 */
    char path[PATH_MAX];
    struct fat_hold hold;               /* a file is written by its path */
};

static struct file console = { .type = F_CONSOLE, .refs = 1 };

struct file *file_console(void)
{
    return &console;
}

int file_is_console(const struct file *f)
{
    return f->type == F_CONSOLE;
}

static struct file *file_new(enum file_type type)
{
    struct file *f = kmalloc(sizeof(*f));
    if (!f)
        return 0;
    memset(f, 0, sizeof(*f));
    f->type = type;
    f->refs = 1;
    return f;
}

/* A program stays in the directory it was started in, while the shell may
 * go elsewhere. */
int file_path(const char *path, char *out)
{
    struct task *t = task_current();
    const char *cwd = path[0] == '/' ? "" : t->pgdir ? t->cwd : fat_cwd();
    uint32_t n = strlen(cwd), len = strlen(path);
    if (n + 1 + len + 1 > PATH_MAX)
        return -1;
    memcpy(out, cwd, n);
    if (n > 1)
        out[n++] = '/';
    memcpy(out + n, path, len + 1);
    return 0;
}

struct file *file_open(const char *path, int mode)
{
    if (mode != O_RDONLY && mode != O_WRONLY && mode != O_APPEND)
        return 0;

    struct file *f = file_new(mode == O_RDONLY ? F_READ : F_WRITE);
    if (!f)
        return 0;
    if (file_path(path, f->path) < 0) {
        console_puts("path too long\n");
        goto fail;
    }

    /* Refuse a bad path now, not when the data is lost at close. */
    if (mode != O_RDONLY &&
        (fat_check_write(f->path) < 0 ||
         fat_hold_parent(&f->hold, f->path,
                         "a file in it is still being written") < 0))
        goto fail;
    if (mode == O_RDONLY && !(f->buf = fat_read_file(f->path, &f->size)))
        goto fail;
    f->append = mode == O_APPEND;
    return f;

fail:
    kfree(f);
    return 0;
}

int file_pipe(struct file **rd, struct file **wr)
{
    struct pipe *p = kmalloc(sizeof(*p));
    *rd = file_new(F_PIPE_RD);
    *wr = file_new(F_PIPE_WR);
    if (!p || !*rd || !*wr) {
        kfree(p);
        kfree(*rd);
        kfree(*wr);
        return -1;
    }
    p->head = p->tail = 0;
    p->readers = p->writers = 1;
    (*rd)->pipe = (*wr)->pipe = p;
    return 0;
}

struct file *file_socket(const struct socket_ops *ops, void *s)
{
    struct file *f = file_new(F_SOCKET);
    if (f) {
        f->ops = ops;
        f->socket = s;
    }
    return f;
}

/* The one behind f, if it is of that kind. */
void *file_get_socket(const struct file *f, const struct socket_ops *ops)
{
    return f->type == F_SOCKET && f->ops == ops ? f->socket : 0;
}

uint32_t file_ready(struct file *f)
{
    return f->type == F_SOCKET ? f->ops->ready(f->socket)
                               : POLL_READ | POLL_WRITE;
}

struct file *file_ref(struct file *f)
{
    f->refs++;
    return f;
}

/* Add the collected data to the end of the file. The old contents are read
 * only now, because others may have added to them in the meantime. */
static int append(struct file *f)
{
    int exists = fat_check_write(f->path);
    if (exists <= 0)
        return exists < 0 ? -1 : fat_write_file(f->path, f->buf, f->size);
    if (!f->size)
        return 0;

    int rc = -1;
    uint32_t old_size;
    uint8_t *old = fat_read_file(f->path, &old_size), *all = 0;
    int fits = old && old_size <= FILE_MAX - f->size;
    if (fits)
        all = kmalloc(old_size + f->size);
    if (all) {
        memcpy(all, old, old_size);
        memcpy(all + old_size, f->buf, f->size);
        rc = fat_write_file(f->path, all, old_size + f->size);
    } else {
        kprintf("%s not saved: %s\n", f->path,
                fits ? "out of memory" : old ? "too big" : "can't add to it");
    }
    kfree(all);
    kfree(old);
    return rc;
}

int file_close(struct file *f)
{
    if (--f->refs > 0 || f->type == F_CONSOLE)
        return 0;

    int rc = 0;
    struct pipe *p = f->pipe;
    if (f->type == F_WRITE && f->no_save) {
        /* Better the old file than the first part of the new one. */
        if (*f->no_save)
            kprintf("%s not saved: %s\n", f->path, f->no_save);
        rc = -1;
    } else if (f->type == F_WRITE) {
        rc = f->append ? append(f) : fat_write_file(f->path, f->buf, f->size);
    }
    if (f->type == F_SOCKET)
        f->ops->close(f->socket, f->no_save != 0);
    fat_release(&f->hold);
    if (p) {
        if (f->type == F_PIPE_RD)
            p->readers--;
        else
            p->writers--;
        task_wakeup(p);         /* the other side sees EOF or no reader */
        if (!p->readers && !p->writers)
            kfree(p);
    }
    kfree(f->buf);
    kfree(f);
    return rc;
}

void file_discard(struct file *f, const char *why)
{
    f->no_save = why;
}

/* Sleep until the pipe changes. -1 if the task was killed meanwhile. */
static int pipe_wait(struct pipe *p)
{
    uint32_t flags = irq_save();
    int rc = task_sleep(p);
    irq_restore(flags);
    return rc;
}

static int pipe_read(struct pipe *p, uint8_t *dst, uint32_t n)
{
    while (p->head == p->tail) {
        if (!p->writers || !n)
            return 0;
        if (pipe_wait(p) < 0)
            return -1;
    }
    uint32_t got = 0;
    while (got < n && p->tail != p->head)
        dst[got++] = p->data[p->tail++ % PIPE_SIZE];
    task_wakeup(p);
    return (int)got;
}

static int pipe_write(struct pipe *p, const uint8_t *src, uint32_t n)
{
    for (uint32_t done = 0; done < n; ) {
        if (!p->readers) {
            /* Nobody will ever read this. Most programs don't check for
             * that, so end them, as SIGPIPE would. */
            task_kill(task_current(), KILL_PIPE);
            return -1;
        }
        if (p->head - p->tail == PIPE_SIZE) {
            if (pipe_wait(p) < 0)
                return -1;
            continue;
        }
        while (done < n && p->head - p->tail < PIPE_SIZE)
            p->data[p->head++ % PIPE_SIZE] = src[done++];
        task_wakeup(p);
    }
    return (int)n;
}

int file_read(struct file *f, void *dst, uint32_t n)
{
    switch (f->type) {
    case F_CONSOLE:
        return console_read(dst, n);
    case F_PIPE_RD:
        return pipe_read(f->pipe, dst, n);
    case F_SOCKET:
        return f->ops->read(f->socket, dst, n);
    case F_READ:
        if (n > f->size - f->pos)
            n = f->size - f->pos;
        memcpy(dst, f->buf + f->pos, n);
        f->pos += n;
        return (int)n;
    default:
        return -1;
    }
}

/* Can this pipe or socket be read without waiting? */
static int has_input(struct file *f)
{
    if (f->type == F_SOCKET)
        return f->ops->ready(f->socket) & POLL_READ;
    return f->pipe->head != f->pipe->tail || !f->pipe->writers;
}

int file_wait(struct file *f, uint32_t ticks)
{
    uint32_t start = timer_ticks(), flags;
    int r = 0;
    switch (f->type) {
    case F_CONSOLE:
        return console_ready(ticks);
    case F_PIPE_RD:
    case F_SOCKET:
        flags = irq_save();
        while (!has_input(f) && !r)
            r = task_sleep_until(f->type == F_SOCKET ? f->socket : f->pipe,
                                 start, ticks);
        irq_restore(flags);
        return r < 0 ? -1 : !r;
    case F_READ:
        return 1;
    default:
        return -1;
    }
}

/* Make room for n more bytes, doubling so that appends stay cheap. */
static int file_grow(struct file *f, uint32_t n)
{
    if (n > FILE_MAX || f->size > FILE_MAX - n)
        return -1;
    if (f->size + n <= f->cap)
        return 0;

    uint32_t cap = f->cap < 4096 ? 4096 : f->cap;
    while (cap < f->size + n)
        cap *= 2;
    uint8_t *buf = kmalloc(cap);
    if (!buf)
        return -1;
    memcpy(buf, f->buf, f->size);
    kfree(f->buf);
    f->buf = buf;
    f->cap = cap;
    return 0;
}

int file_write(struct file *f, const void *src, uint32_t n)
{
    switch (f->type) {
    case F_CONSOLE:
        for (uint32_t i = 0, run = 0; i < n; i++, run++) {
            /* Slow enough to let others run, and to notice Ctrl-C. If they
             * print something, it shouldn't be inside of a character, but
             * an escape sequence may never end. */
            if (run >= 255 && (!console_partial() || run >= 511)) {
                run = 0;
                task_yield();
                if (task_current()->killed)
                    return -1;
            }
            console_putc(((const char *)src)[i]);
        }
        return (int)n;
    case F_PIPE_WR:
        return pipe_write(f->pipe, src, n);
    case F_SOCKET:
        return f->ops->write(f->socket, src, n);
    case F_WRITE:
        if (!f->no_save && file_grow(f, n) < 0)
            f->no_save = n > FILE_MAX || f->size > FILE_MAX - n
                ? "too big" : "out of memory";
        if (f->no_save)
            return -1;
        memcpy(f->buf + f->size, src, n);
        f->size += n;
        return (int)n;
    default:
        return -1;
    }
}
