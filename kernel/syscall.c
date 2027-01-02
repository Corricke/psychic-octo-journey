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
#include "screen.h"
#include "keyboard.h"
#include "gfx.h"
#include "machine.h"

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

static int sys_close(uint32_t fd, int discard)
{
    struct file *f = fd_get(fd);
    if (!f)
        return -1;
    struct task *t = task_current();
    if (discard)                /* the user knows of only one */
        file_discard(f, f == t->out ? INCOMPLETE : "");
    t->fds[fd] = 0;
    if (f == t->out)
        t->out = 0;             /* another file may get its address */
    int rc = file_close(f);
    return discard ? 0 : rc;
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

/* Make the heap n bytes longer; returns where the new memory starts. If n is
 * negative, give so many bytes back; returns where they ended. */
static int sys_sbrk(uint32_t n)
{
    struct task *t = task_current();
    uint32_t old = t->brk;
    if ((int32_t)n < 0) {
        if (-n > old - USER_BASE)
            return -1;
        t->brk = old + n;
        paging_drop_user(t->pgdir, t->brk, old);
        return (int)old;
    }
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
    uint32_t start = timer_ticks();
    int r;
    while ((r = task_sleep_until(0, start, n)) == 0)
        ;
    return r < 0 ? -1 : 0;
}

/* A descriptor for something on the network. For ACCEPT, b says where to put
 * the address of who has called. For CONNECT and UDP, c is 1 for a program that
 * doesn't want to wait. */
static int sys_socket(uint32_t call, uint32_t a, uint32_t b, uint32_t c)
{
    struct task *t = task_current();
    struct file *f = 0;
    uint32_t from = 0;
    int fd = 0, rc;
    while (fd < TASK_FDS - 1 && t->fds[fd])
        fd++;
    if (fd == TASK_FDS - 1)     /* net_poll couldn't say it can be written */
        return NET_NO_ROOM;
    if ((call == SYS_CONNECT || call == SYS_UDP) && c > 1)
        return NET_FAILED;

    if (call == SYS_CONNECT)
        rc = tcp_connect(a, b, !c, &f);
    else if (call == SYS_UDP)
        rc = udp_open(a, b, !c, &f);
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

/* Copy a path from a program, as an absolute one. */
static int user_path(uint32_t path, char full[PATH_MAX])
{
    int len = user_strnlen(path, PATH_ARG_MAX + 1);
    if (len < 0)
        return -1;
    if (len > PATH_ARG_MAX || file_path((const char *)path, full) < 0) {
        console_puts("path too long\n");
        return -1;
    }
    return 0;
}

/* For SYS_REMOVE, `to` says whether a read-only file may go as well. */
static int sys_files(uint32_t call, uint32_t path, uint32_t to)
{
    static char full[PATH_MAX], full_to[PATH_MAX];  /* not on the stack */
    if ((call == SYS_REMOVE && to > 1) || user_path(path, full) < 0 ||
        (call == SYS_RENAME && user_path(to, full_to) < 0))
        return -1;
    return call == SYS_REMOVE ? fat_rm(full, (int)to) :
           call == SYS_MKDIR ? fat_mkdir(full) : fat_rename(full, full_to, 0);
}

/* A layout of the keyboard: 1 if it is in use, 0 if not, -1 if there is none
 * of that number. */
static int sys_layout(int i, uint32_t to)
{
    struct keyboard_layout l;
    const char *country;
    int used;
    const char *name = keyboard_layout(i, &country, &used);
    if (!name || !user_range(to, sizeof(l)))
        return -1;
    memset(&l, 0, sizeof(l));
    memcpy(l.name, name, strlen(name));
    memcpy(l.country, country, strlen(country));
    memcpy((void *)to, &l, sizeof(l));
    return used;
}

/* What only the program can do that has the screen. */
static int sys_screen(uint32_t call, uint32_t a, uint32_t b, uint32_t c)
{
    if (!screen_has(task_current()))
        return -1;
    switch (call) {
    case SYS_SHOW:
        if (b > c || c > SCREEN_H ||
            !user_range(a + b * SCREEN_PITCH, (c - b) * SCREEN_PITCH))
            return -1;
        gfx_show((const uint32_t *)a, (int)b, (int)c);
        return 0;
    case SYS_EVENT:
        return user_range(a, sizeof(struct event))
            ? screen_event((struct event *)a, b) : -1;
    case SYS_POINTER:
        if (a && !user_range(a, sizeof(struct pointer)))
            return -1;
        gfx_pointer((const struct pointer *)a);
        return 0;
    case SYS_LOOK:
        if (!user_range(a, sizeof(struct console_view)))
            return -1;
        screen_look((struct console_view *)a);
        return 0;
    case SYS_TYPE:
        if (!a) {
            console_forget();
            return 0;
        }
        return user_range(a, b) ? console_type((const char *)a, (int)b) : -1;
    case SYS_MESSAGE:
        return b && user_range(a, b)
            ? screen_last_message((char *)a, (int)b) : -1;
    case SYS_POWER:
        if (a == POWER_OFF || a == POWER_RESTART)
            machine_power((int)a);
        return -1;
    case SYS_SETTING:
        return machine_setting((int)a, (int)b);
    case SYS_LAYOUT:
        return sys_layout((int)a, b);
    case SYS_UNSAVED:
        return a > 1 ? -1 : (screen_unsaved((int)a), 0);
    }
    return -1;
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
    case SYS_DISCARD:
        return sys_close(r->ebx, r->eax == SYS_DISCARD);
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
        return r->ebx > RAW_KEYS ? -1 : console_set_raw((int)r->ebx);
    case SYS_SLEEP:
        return sys_sleep(r->ebx);
    case SYS_WAITKEY: {
        struct file *f = fd_get(0);
        return f ? file_wait(f, r->ebx) : -1;
    }
    case SYS_TONE:
        return console_tone(r->ebx);
    case SYS_NETUP:
        return net_up(r->ebx, r->ecx);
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
        return sys_socket(r->eax, r->ebx, r->ecx, r->edx);
    case SYS_POLL:
        return net_poll(r->ebx, r->ecx);
    case SYS_RANDOM:
        return (int)random_u32();
    case SYS_LIST:
        return sys_list(r->ebx, r->ecx, r->edx);
    case SYS_TAKE:
        return r->ebx > 1 ? -1 : screen_take((int)r->ebx);
    case SYS_SHOW:
    case SYS_EVENT:
    case SYS_POINTER:
    case SYS_LOOK:
    case SYS_TYPE:
    case SYS_MESSAGE:
    case SYS_POWER:
    case SYS_SETTING:
    case SYS_LAYOUT:
    case SYS_UNSAVED:
        return sys_screen(r->eax, r->ebx, r->ecx, r->edx);
    case SYS_REMOVE:
    case SYS_RENAME:
    case SYS_MKDIR:
        return sys_files(r->eax, r->ebx, r->ecx);
    case SYS_MACHINE:
        if (!user_range(r->ebx, sizeof(struct machine)))
            return -1;
        machine_info((struct machine *)r->ebx);
        return 0;
    case SYS_REPORT:
        return r->ecx && user_range(r->ebx, r->ecx)
            ? fat_report((char *)r->ebx, r->ecx) : -1;
    default:
        return -1;
    }
}
