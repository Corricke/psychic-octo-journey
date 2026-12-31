#include "lib.h"
#include "http.h"
#include "screen.h"

/* fetch <url> [file]: get something from a web server and print it, or save
 * it in a file. */

static const char *file;        /* or 0 to print it */
static int out = 1;             /* where it goes */
static unsigned size;           /* what has gone there */
static unsigned total;          /* how much there will be, 0 if unknown */
static unsigned began;          /* when the data did */
static int shown;

static void end_progress(void)
{
    if (shown)
        fdprintf(2, "\r\x1b[K");
    shown = 0;
}

/* What there is so far isn't saved then, and an old file stays. */
static void fail(const char *what, const char *why)
{
    end_progress();
    fdprintf(2, "fetch: %s%s%s\n", what, *what && *why ? ": " : "", why);
    discard(out);
    exit(1);
}

static void show_progress(void)
{
    static unsigned last;
    unsigned now = ticks();
    if (!file || now - began < SECOND || now - last < SECOND / 2 ||
        conmode(0) < 0)         /* somebody may be typing there */
        return;
    last = now;
    shown = 1;
    if (total)
        fdprintf(2, "\r%u of %u KiB ", size / 1024, total / 1024);
    else
        fdprintf(2, "\r%u KiB ", size / 1024);
}

/* If nobody wants any more of what is printed, that is no error of ours. But
 * a file that can't be saved is one: then the kernel says why. */
static void finish(int complete)
{
    end_progress();
    if (close(out) == 0 && complete)
        return;
    if (file)
        fdprintf(2, "fetch: cannot save %s\n", file);
    exit(1);
}

/* The head of the answer has come. */
static void begin(const struct http_info *info)
{
    if (info->status >= 300)    /* what follows is only about that */
        fail(info->host, info->reason);
    total = info->length;
    if (file) {
        struct machine m;
        machine_info(&m);
        if (total / 1024 > m.disk_free)
            fail(file, "there isn't enough room for it on the disk");
        out = open(file, O_WRONLY);
        if (out < 0)
            exit(1);            /* the kernel has said why */
    }
    began = ticks();
}

int main(const char *args)
{
    static char url[URL_MAX], buf[4096];
    char address[ARGS_MAX], name[ARGS_MAX];
    const char *rest = next_word(args, address, sizeof(address));
    if (rest)
        rest = next_word(rest, name, sizeof(name));
    if (!rest || *rest || !*address || *address == '-' || *name == '-') {
        fdprintf(2, "usage: fetch <url> [file]   "
                    "(without a file it is printed)\n");
        return 1;
    }
    file = *name ? name : 0;
    const char *wrong = url_join(url, 0, address);
    if (wrong)
        fail("", wrong);

    int rc = net_start();       /* it says so if that takes long */
    if (rc < 0)
        fail("", net_error(rc));
    struct http *h = http_open(url);
    if (!h)
        fail("", "out of memory");
    const struct http_info *info = 0;
    int n;
    do {
        n = http_read(h, buf, sizeof(buf));
        if (!info && (info = http_info(h)))
            begin(info);
        if (n == HTTP_LATER)
            net_wait(http_wants(h), SECOND);
        else if (n < 0)
            fail("", http_error(h));
        else if (write(out, buf, n) != n)
            finish(0);
        else
            size += (unsigned)n;
        if (info)
            show_progress();
    } while (n);
    http_close(h);
    finish(1);
    if (file)
        printf("%u bytes saved\n", size);
    return 0;
}
