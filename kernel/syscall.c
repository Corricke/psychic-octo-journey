#include "syscall.h"
#include "console.h"
#include "timer.h"
#include "task.h"
#include "paging.h"
#include "file.h"
#include "string.h"

#define PATH_ARG_MAX 80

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

/* fd 0: console. Blocks for the first byte, then drains what's pending. */
static int read_console(char *buf, uint32_t len)
{
    if (len == 0)
        return 0;
    uint32_t got = 0;
    buf[got++] = console_getc();
    int c;
    while (got < len && (c = console_trygetc()) >= 0)
        buf[got++] = (char)c;
    return (int)got;
}

int syscall_dispatch(struct regs *r)
{
    int pid = task_current()->pid;

    /* The gate arrives with interrupts off. Turn them on so that serial
     * input isn't lost during long disk operations. */
    __asm__ volatile ("sti");

    switch (r->eax) {
    case SYS_EXIT:
        task_exit((int)r->ebx);     /* does not return */
        return 0;
    case SYS_PUTC:
        console_putc((char)r->ebx);
        return 0;
    case SYS_GETC:
        return console_getc();
    case SYS_PUTS: {
        const char *s = (const char *)r->ebx;
        int len = user_strnlen(r->ebx, 4096);
        if (len < 0)
            return -1;
        for (int i = 0; i < len; i++)
            console_putc(s[i]);
        return 0;
    }
    case SYS_TICKS:
        return (int)timer_ticks();
    case SYS_YIELD:
        __asm__ volatile ("cli");
        schedule();
        return 0;
    case SYS_OPEN: {
        int len = user_strnlen(r->ebx, PATH_ARG_MAX + 1);
        if (len < 0 || len > PATH_ARG_MAX)
            return -1;
        return file_open(pid, (const char *)r->ebx, (int)r->ecx);
    }
    case SYS_CLOSE:
        return file_close(pid, (int)r->ebx);
    case SYS_READ: {
        if (!user_range(r->ecx, r->edx))
            return -1;
        int fd = (int)r->ebx;
        if (fd == 0)
            return read_console((char *)r->ecx, r->edx);
        return file_read(pid, fd, (void *)r->ecx, r->edx);
    }
    case SYS_WRITE: {
        if (!user_range(r->ecx, r->edx))
            return -1;
        int fd = (int)r->ebx;
        if (fd == 1 || fd == 2) {
            const char *s = (const char *)r->ecx;
            for (uint32_t i = 0; i < r->edx; i++)
                console_putc(s[i]);
            return (int)r->edx;
        }
        return file_write(pid, fd, (const void *)r->ecx, r->edx);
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
    default:
        return -1;
    }
}
