#include "file.h"
#include "fat.h"
#include "heap.h"
#include "net.h"
#include "console.h"
#include "string.h"
#include "task.h"
#include "timer.h"

#define PIPE_SIZE  4096u

enum file_type { F_CONSOLE, F_READ, F_WRITE, F_PIPE_RD, F_PIPE_WR,
                 F_SOCKET };

struct pipe {
    uint32_t head, tail;                /* running totals; head - tail used */
    int readers, writers;               /* ends still open */
    int broken;                         /* what came in isn't all: see
                                         * file_discard */
    uint8_t data[PIPE_SIZE];
};

struct file {
    enum file_type type;
    int refs;
    struct pipe *pipe;
    const struct socket_ops *ops;
    void *socket;
    uint8_t *buf;                       /* a piece of the file */
    uint32_t size;                      /* valid bytes in buf */
    uint32_t cap;                       /* allocated bytes in buf */
    uint32_t pos;                       /* read cursor in buf */
    struct fat_reader in;               /* the pieces after this one, */
    int failed;                         /* unless one can't be read */
    struct fat_writer out;              /* the pieces before it */
    int append, tail;                   /* what fat_append needs */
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

/* Get the next piece. 1, 0 if there is none, or -1 on an error. */
static int next_piece(struct file *f)
{
    uint32_t n = f->in.size - f->in.pos;
    if (f->failed || !n)
        return f->failed ? -1 : 0;
    if (n > FAT_PIECE)
        n = FAT_PIECE;
    f->pos = f->size = 0;
    f->failed = fat_read(&f->in, f->buf, n) < 0;
    if (!f->failed)
        f->size = n;
    if (f->failed || f->in.pos == f->in.size)
        fat_close(&f->in);
    return f->failed ? -1 : 1;
}

/* Open f->path to read it, with its first piece. */
static int open_read(struct file *f)
{
    if (fat_open(f->path, &f->in) < 0)
        return -1;
    uint32_t n = f->in.size;
    f->buf = kmalloc(!n ? 1 : n < FAT_PIECE ? n : FAT_PIECE);
    if (!f->buf)
        console_puts("out of memory\n");
    if (f->buf && next_piece(f) >= 0)
        return 0;
    fat_close(&f->in);
    kfree(f->buf);
    return -1;
}

/* Refuse a bad path now, not when the data is lost at close. */
static int open_write(struct file *f)
{
    int found = f->append ? fat_tail(f->path) : fat_check_write(f->path);
    if (f->append && found > 0)
        f->size = (uint32_t)(f->tail = found);
    return found < 0 ? -1 : fat_hold_parent(&f->hold, f->path,
                                "a file in it is still being written");
}

struct file *file_open(const char *path, int mode)
{
    int reading = mode == O_RDONLY || mode == O_TRY;
    if (!reading && mode != O_WRONLY && mode != O_APPEND)
        return 0;

    struct file *f = file_new(reading ? F_READ : F_WRITE);
    if (!f)
        return 0;
    f->append = mode == O_APPEND;
    if (file_path(path, f->path) < 0)
        console_puts("path too long\n");
    else if ((mode != O_TRY || !fat_is_missing(f->path)) &&
             (reading ? open_read(f) : open_write(f)) == 0)
        return f;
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
    p->broken = 0;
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

/* Make room for n more bytes, doubling so that appends stay cheap. */
static int file_grow(struct file *f, uint32_t n)
{
    if (f->size + n <= f->cap)
        return 0;
    uint32_t cap = f->cap < 4096 ? 4096 : f->cap;
    while (cap < f->size + n)
        cap *= 2;
    uint8_t *buf = kmalloc(cap);
    if (!buf)
        return -1;
    memset(buf, 0, f->size);
    if (f->buf)
        memcpy(buf, f->buf, f->size);
    kfree(f->buf);
    f->buf = buf;
    f->cap = cap;
    return 0;
}

static const char no_room[] = "disk full or write error";

/* Take up to a piece of data that is to be written. A full piece goes to the
 * disk only when more comes: most files have just the one. */
static int collect(struct file *f, const uint8_t *src, uint32_t n)
{
    while (n && !f->no_save) {
        uint32_t part = FAT_PIECE - f->size;
        if (part > n)
            part = n;
        if (!part) {
            if (fat_write(&f->out, f->buf) < 0)
                f->no_save = no_room;
            f->size = 0;
        } else if (file_grow(f, part) < 0) {
            f->no_save = "out of memory";
        } else {
            memcpy(f->buf + f->size, src, part);
            f->size += part;
            src += part;
            n -= part;
        }
    }
    return f->no_save ? -1 : 0;
}

/*
 * What is added to a file has room for the end of that in front (see
 * fat_append). Somebody else has added to the file since then, or replaced
 * it, and now it takes another amount: write everything once more.
 */
static void lay_out_again(struct file *f, int tail)
{
    struct fat_reader in = { .size = f->out.size, .first = f->out.first };
    struct fat_writer old = f->out;
    uint8_t *buf = f->buf, *part = in.size ? kmalloc(FAT_PIECE) : 0;
    uint32_t size = f->size, skip = (uint32_t)f->tail;
    f->out = (struct fat_writer){ 0 };
    f->buf = 0;
    f->cap = 0;
    f->size = (uint32_t)(f->tail = tail);
    if (in.size && !part)
        f->no_save = "out of memory";
    while (in.pos < in.size && !f->no_save) {
        if (fat_read(&in, part, FAT_PIECE) < 0)
            f->no_save = INCOMPLETE;
        else
            collect(f, part + skip, FAT_PIECE - skip);
        skip = 0;
        if (f->hold.alone == 1)
            task_yield();
    }
    collect(f, buf + skip, size - skip);
    fat_drop(&old);
    kfree(part);
    kfree(buf);
}

/*
 * If somebody saves the file more often than it takes to lay out what is
 * added, that would never come to an end. So whoever was too late once has
 * the directory for himself after that, and the others wait here. Only moving
 * and removing files goes on: who is too late once more because of that gives
 * nobody a turn before he is done.
 */
static int save(struct file *f)
{
    while (!f->no_save) {
        if (fat_has_to_wait(&f->hold)) {
            task_resched = 1;
            task_yield();
            continue;
        }
        int tail = f->append ? fat_tail(f->path) : 0;
        if (tail == f->tail)
            break;
        if (tail < 0) {
            f->no_save = "";            /* it has said why */
        } else {
            f->hold.alone++;
            lay_out_again(f, tail);
        }
    }
    if (!f->no_save)
        return f->append ? fat_append(f->path, &f->out, f->buf, f->size)
                         : fat_save(f->path, &f->out, f->buf, f->size);
    /* Better the old file than the first part of the new one. */
    fat_drop(&f->out);
    if (f->no_save == no_room)          /* as fat_save says it */
        kprintf("%s: %s not saved\n", no_room, f->path);
    else if (*f->no_save)
        kprintf("%s not saved: %s\n", f->path, f->no_save);
    return -1;
}

int file_close(struct file *f)
{
    if (--f->refs > 0 || f->type == F_CONSOLE)
        return 0;

    int rc = 0;
    struct pipe *p = f->pipe;
    if (f->type == F_WRITE)
        rc = save(f);
    if (f->type == F_READ)
        fat_close(&f->in);
    if (f->type == F_SOCKET)
        f->ops->close(f->socket, f->no_save != 0);
    fat_release(&f->hold);
    if (p) {
        if (f->type == F_PIPE_RD) {
            p->readers--;
        } else {
            p->writers--;
            p->broken |= f->no_save != 0;
        }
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
    if (!f->no_save)
        f->no_save = why;
}

void file_failed(struct file *f, int crashed)
{
    if ((f->type == F_WRITE && f->out.size + f->size == (uint32_t)f->tail) ||
        (f->type == F_PIPE_WR && (crashed || !f->pipe->head)))
        file_discard(f, "");
}

static int pipe_read(struct pipe *p, uint8_t *dst, uint32_t n)
{
    while (p->head == p->tail) {
        if (!p->writers || !n)
            return n && p->broken ? -1 : 0;
        if (task_sleep(p) < 0)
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
            if (task_sleep(p) < 0)
                return -1;
            continue;
        }
        while (done < n && p->head - p->tail < PIPE_SIZE)
            p->data[p->head++ % PIPE_SIZE] = src[done++];
        task_wakeup(p);
    }
    return (int)n;
}

/* Between two pieces: another task may have waited all the time. */
static int next_turn(void)
{
    task_yield();
    return task_current()->killed ? -1 : 0;
}

static int read_pieces(struct file *f, uint8_t *dst, uint32_t n)
{
    for (uint32_t done = 0; ; ) {
        uint32_t part = f->size - f->pos;
        if (part > n - done)
            part = n - done;
        memcpy(dst + done, f->buf + f->pos, part);
        f->pos += part;
        done += part;
        if (done == n)
            return (int)n;
        if (done && f->in.pos < f->in.size && next_turn() < 0)
            return -1;
        /* Meanwhile somebody else may have read from this file, too. */
        int r = f->pos < f->size ? 1 : next_piece(f);
        if (r <= 0)
            return r < 0 ? -1 : (int)done;
    }
}

static int write_pieces(struct file *f, const uint8_t *src, uint32_t n)
{
    for (uint32_t done = 0, part; done < n; done += part) {
        part = n - done < FAT_PIECE ? n - done : FAT_PIECE;
        if ((done && next_turn() < 0) || collect(f, src + done, part) < 0)
            return -1;
    }
    return f->no_save ? -1 : (int)n;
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
        return read_pieces(f, dst, n);
    default:
        return -1;
    }
}

/* Can this pipe or socket be read without waiting? */
static int has_input(struct file *f)
{
    if (f->type == F_SOCKET)
        return (f->ops->ready(f->socket) & POLL_READ) != 0;
    return f->pipe->head != f->pipe->tail || !f->pipe->writers;
}

int file_wait(struct file *f, uint32_t ticks)
{
    uint32_t start = timer_ticks();
    int r = 0;
    switch (f->type) {
    case F_CONSOLE:
        return console_ready(ticks);
    case F_PIPE_RD:
    case F_SOCKET:
        while (!has_input(f) && !r)
            r = task_sleep_until(f->type == F_SOCKET ? f->socket : f->pipe,
                                 start, ticks);
        if (r > 0 && f->type == F_SOCKET) {
            r = net_catch_up();
            return r < 0 ? -1 : has_input(f);
        }
        return r < 0 ? -1 : !r;
    case F_READ:
        return 1;
    default:
        return -1;
    }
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
        return write_pieces(f, src, n);
    default:
        return -1;
    }
}
