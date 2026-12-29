#include "inet.h"

/* Hands every kind of bad pointer to every syscall that takes one. Each
 * call must fail with -1, and the program must live to report it. */

static int bad;

static void want_fail(const char *what, int r)
{
    if (r != -1) {
        puts("NOT REJECTED: ");
        puts(what);
        puts("\n");
        bad++;
    }
}

int main(const char *args)
{
    static const unsigned ptrs[] = {
        0,                      /* null */
        0x10000,                /* kernel image */
        0x3FFFFFFF,             /* last byte below the user window */
        0x40200000,             /* inside the window, never mapped */
        0x40400000,             /* first byte above the stack */
        0x80000000,             /* far above */
        0xFFFFFFFF,             /* wraps around */
    };
    static char page_end[1];
    static struct dir_entry entry;
    unsigned pos = 0;

    (void)args;
    int in = open("/hello.txt", O_RDONLY);
    int out = open("/bad.txt", O_WRONLY);

    for (unsigned i = 0; i < sizeof(ptrs) / sizeof(ptrs[0]); i++) {
        void *p = (void *)ptrs[i];
        want_fail("puts", _sys(4, (int)p, 0, 0));
        want_fail("open", open(p, O_RDONLY));
        want_fail("read", read(in, p, 16));
        want_fail("read console", read(0, p, 16));
        want_fail("write", write(out, p, 16));
        want_fail("write console", write(1, p, 16));
        want_fail("getargs", getargs(p, 16));
        want_fail("list_dir", list_dir(p, &pos, &entry));
        want_fail("list_dir position", list_dir("/", p, &entry));
        want_fail("list_dir entry", list_dir("/", &pos, p));
        want_fail("net_info", net_info(p));
        want_fail("net_accept", net_accept(in, p));
    }

    /* Good start, bad end; and a length that wraps the address. */
    want_fail("long write", write(out, page_end, 0x100000));
    want_fail("wrapping write", write(out, page_end, -1));
    want_fail("wrapping read", read(in, page_end, -1));
    want_fail("net_accept", net_accept(in, &pos));      /* it's a file */
    want_fail("net_wait", net_wait(CAN_READ(9), 1));    /* not open */
    want_fail("net_wait", net_wait(1u << 31, 1));

    /* Memory that was given back, and more of it than there is. */
    char *lent = sbrk(8192);
    want_fail("sbrk", (int)sbrk(-0x7FFFFFFF));
    want_fail("sbrk", (int)sbrk(-0x7FFFFFFF - 1));
    sbrk(-8192);
    want_fail("given back", write(out, lent + 4096, 1));

    /* An unterminated string running off the top of the stack. */
    char *top = (char *)0x403FFFF0;
    for (int i = 0; i < 16; i++)
        top[i] = 'A';
    want_fail("unterminated", _sys(4, (int)top, 0, 0));

    close(in);
    close(out);
    puts(bad ? "badptr: FAILED\n" : "badptr: all rejected\n");
    return bad;
}
