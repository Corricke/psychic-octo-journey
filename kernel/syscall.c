#include "syscall.h"
#include "console.h"
#include "timer.h"
#include "task.h"
#include "paging.h"
#include "file.h"
#include "fat.h"
#include "frame.h"
#include "string.h"
#include "io.h"
#include "net.h"
#include "random.h"

#define PATH_ARG_MAX (NAME_SIZE - 1)

/* User programs may pass any pointer at all. Touching a bad one here
 * would be a kernel page fault, so nothing is read or written through a
 * user pointer until one of these has approved it. */
static int user_range(uint32_t ptr, uint32_t len)
{
    return paging_user_ok(task_current()->pgdir, ptr, len);
}

/* Length of a user string, at most max. -1 if it runs into bad memory. */
static int user_strnlen(uint32_t ptr, uint32_t max)
{
    for (uint32_t n = 0; n < max; n++) {
        /* One check per page, and one for the first byte. */
        if ((n == 0 || (ptr + n) % PAGE_SIZE == 0) && !user_range(ptr + n, 1))
            return -1;
        if (!((const char *)ptr)[n])
            return (int)n;
    }
    return (int)max;
}

static struct file *fd_get(uint32_t fd)
{
    return fd < TASK_FDS ? task_current()->fds[fd] : 0;
}

static int sys_open(uint32_t path, int mode)
{
    struct task *t = task_current();
    int len = user_strnlen(path, PATH_ARG_MAX + 1);
    if (len <= 0)
        return -1;
    if (len > PATH_ARG_MAX) {
        console_puts("file name too long\n");
        return -1;
    }
    for (int fd = 0; fd < TASK_FDS; fd++) {
        if (!t->fds[fd]) {
            t->fds[fd] = file_open((const char *)path, mode);
            if (t->fds[fd])
                return fd;
            static char full[PATH_MAX];         /* not on the small stack */
            return file_path((const char *)path, full) == 0 &&
                   fat_is_missing(full) ? E_MISSING : -1;
        }
    }
    console_puts("too many open files\n");
    return -1;
}

static int sys_close(uint32_t fd)
{
    struct file *f = fd_get(fd);
    if (!f)
        return -1;
    struct task *t = task_current();
    t->fds[fd] = 0;
    if (f == t->out)
        t->out = 0;             /* another file may get its address */
    return file_close(f);
}

/* One key from the console, or one byte of whatever stdin is. */
static int sys_getc(void)
{
    struct file *f = fd_get(0);
    if (!f)
        return -1;
    if (file_is_console(f)) {
        int key = console_getc();
        return key == CTRL('d') && !task_current()->raw ? -1 : key;
    }
    uint8_t c;
    return file_read(f, &c, 1) == 1 ? c : -1;
}

static int write_out(const void *src, uint32_t n)
{
    struct file *f = fd_get(1);
    return f ? file_write(f, src, n) : -1;
}

/* Grow the heap by n bytes; returns where the new memory starts. */
static int sys_sbrk(uint32_t n)
{
    struct task *t = task_current();
    uint32_t old = t->brk;
    if (n > USER_HEAP_TOP || old > USER_HEAP_TOP - n)
        return -1;
    /* Don't start on what can't be finished: the pages would be stuck. */
    uint32_t pages = (old + n + PAGE_SIZE - 1) / PAGE_SIZE -
                     (old + PAGE_SIZE - 1) / PAGE_SIZE;
    if (pages > frame_free_count())
        return -1;
    for (uint32_t va = old & ~(PAGE_SIZE - 1); va < old + n; va += PAGE_SIZE)
        if (!paging_user_page(t->pgdir, va))
            return -1;
    t->brk = old + n;
    return (int)old;
}

static int sys_sleep(uint32_t n)
{
    uint32_t start = timer_ticks(), flags = irq_save();
    int r;
    while ((r = task_sleep_until(0, start, n)) == 0)
        ;
    irq_restore(flags);
    return r < 0 ? -1 : 0;
}

/* A descriptor for something on the network. `from` is only for ACCEPT:
 * where to put the address of who has called. */
static int sys_socket(uint32_t call, uint32_t a, uint32_t b)
{
    struct task *t = task_current();
    struct file *f = 0;
    uint32_t from = 0;
    int fd = 0, rc;
    while (fd < TASK_FDS && t->fds[fd])
        fd++;
    if (fd == TASK_FDS)
        return NET_NO_ROOM;

    if (call == SYS_CONNECT)
        rc = tcp_connect(a, b, &f);
    else if (call == SYS_UDP)
        rc = udp_open(a, b, &f);
    else if (call == SYS_LISTEN)
        rc = tcp_listen(a, &f);
    else if (!fd_get(a) || !user_range(b, sizeof(from)))
        return NET_FAILED;
    else if ((rc = tcp_accept(fd_get(a), &f, &from)) == 0)
        memcpy((void *)b, &from, sizeof(from));
    if (rc < 0)
        return rc;
    t->fds[fd] = f;
    return fd;
}

/* The next entry of a directory: see fat_list. */
static int sys_list(uint32_t path, uint32_t pos, uint32_t entry)
{
    static struct fat_entry e;          /* not on the small stack */
    static char full[PATH_MAX];
    int len = user_strnlen(path, PATH_ARG_MAX + 1);
    if (len < 0 || len > PATH_ARG_MAX || !user_range(pos, sizeof(uint32_t)) ||
        !user_range(entry, sizeof(e)) ||
        file_path((const char *)path, full) < 0)
        return -1;
    uint32_t at;
    memcpy(&at, (const void *)pos, sizeof(at));
    int rc = fat_list(full, &at, &e);
    memcpy((void *)pos, &at, sizeof(at));
    if (rc > 0)
        memcpy((void *)entry, &e, sizeof(e));
    return rc;
}

int syscall_dispatch(struct regs *r)
{
    /* The gate arrives with interrupts off. Turn them on so that serial
     * input isn't lost during long disk operations. */
    __asm__ volatile ("sti");

    switch (r->eax) {
    case SYS_EXIT:
        task_exit((int)r->ebx);     /* does not return */
        return 0;
    case SYS_PUTC: {
        char c = (char)r->ebx;
        return write_out(&c, 1) == 1 ? 0 : -1;
    }
    case SYS_GETC:
        return sys_getc();
    case SYS_PUTS: {
        int len = user_strnlen(r->ebx, USER_STACK_TOP - USER_BASE);
        if (len < 0)
            return -1;
        return write_out((const void *)r->ebx, (uint32_t)len) == len ? 0 : -1;
    }
    case SYS_TICKS:
        return (int)timer_ticks();
    case SYS_YIELD:
        __asm__ volatile ("cli");
        schedule();
        return 0;
    case SYS_OPEN:
        return sys_open(r->ebx, (int)r->ecx);
    case SYS_CLOSE:
        return sys_close(r->ebx);
    case SYS_READ: {
        struct file *f = fd_get(r->ebx);
        if (!f || !user_range(r->ecx, r->edx))
            return -1;
        return file_read(f, (void *)r->ecx, r->edx);
    }
    case SYS_WRITE: {
        struct file *f = fd_get(r->ebx);
        if (!f || !user_range(r->ecx, r->edx))
            return -1;
        return file_write(f, (const void *)r->ecx, r->edx);
    }
    case SYS_GETARGS: {
        if (r->ecx == 0 || !user_range(r->ebx, r->ecx))
            return -1;
        const char *args = task_current()->args;
        uint32_t len = strlen(args);
        if (len + 1 > r->ecx)
            len = r->ecx - 1;
        memcpy((void *)r->ebx, args, len);
        ((char *)r->ebx)[len] = '\0';
        return (int)len;
    }
    case SYS_SBRK:
        return sys_sbrk(r->ebx);
    case SYS_CONMODE:
        return console_set_raw(r->ebx != 0);
    case SYS_SLEEP:
        return sys_sleep(r->ebx);
    case SYS_WAITKEY: {
        struct file *f = fd_get(0);
        return f ? file_wait(f, r->ebx) : -1;
    }
    case SYS_TONE:
        return console_tone(r->ebx);
    case SYS_NETUP:
        return net_up(r->ebx);
    case SYS_NETINFO:
        if (!user_range(r->ebx, sizeof(struct net_info)))
            return -1;
        return net_get_info((struct net_info *)r->ebx);
    case SYS_PING:
        return net_ping(r->ebx, r->ecx);
    case SYS_CONNECT:
    case SYS_UDP:
    case SYS_LISTEN:
    case SYS_ACCEPT:
        return sys_socket(r->eax, r->ebx, r->ecx);
    case SYS_POLL:
        return net_poll(r->ebx, r->ecx);
    case SYS_RANDOM:
        return (int)random_u32();
    case SYS_LIST:
        return sys_list(r->ebx, r->ecx, r->edx);
    default:
        return -1;
    }
}
