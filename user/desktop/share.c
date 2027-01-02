#include "../inet.h"
#include "../server.h"
#include "desktop.h"
#include "disk.h"

/* Share: as long as this window is open, browsers can take files from the disk,
 * and put new ones on it. ../server.c has all of that; `serve` in the shell is
 * the same without a window. */

#define WIDTH    272
#define HEIGHT   132
#define MARGIN   16
#define LINE     88             /* between what it is, and what happens */
#define VISITORS 2              /* so that Web can go on beside it */
#define IDLE     5              /* ticks that nobody notices */
#define SOON     2
#define PAUSE    (5 * SECOND)   /* before it tries again */

static int is_open;
static int state;               /* 0 if it goes, or why not yet, */
static unsigned since;          /* and when that began */
static char address[48];
static char last[300];          /* what has happened, in one line, */
static const char *reason;      /* and why, or null */
static int is_new;              /* the window doesn't show it yet */

static void say(const char *what, const char *why)
{
    snprintf(last, sizeof(last), "%s", what);
    reason = why;
    is_new = 1;
}

static void hear(const char *name, int what, const char *why)
{
    static const char *const words[] = {
        [IS_TAKEN] = "is being taken…", [WAS_TAKEN] = "was taken.",
        [WAS_NOT_TAKEN] = "was taken only in part.",
        [IS_COMING] = "is coming…", [HAS_COME] = "has come.",
        [HAS_NOT_COME] = "hasn't come.",
    };
    char text[300];
    snprintf(text, sizeof(text), "“%s” %s", name, words[what]);
    say(text, why);
}

static void begin(void)
{
    static const struct server_news news = { .file = hear };
    static char why[100];
    int before = state;
    if (state != NET_NOT_YET)
        since = ticks();
    state = net_ready(since);
    if (!state)
        state = server_open(80, VISITORS, &news);
    if (state == before)
        return;
    if (!state) {
        server_address(address, 80);
        say("Nobody has taken or put anything yet.", 0);
    } else if (state == NET_NOT_YET) {
        say("Waiting for the network…", 0);
    } else if (state == NET_PORT_USED) {
        say("", "This can't begin yet: “serve” in the Terminal does it "
            "already.");
    } else {
        snprintf(why, sizeof(why), "This can't begin yet: %s.",
                 net_error(state));
        say("", why);
    }
}

static unsigned run(struct window *w)
{
    static unsigned busy;       /* when somebody has got something last */
    unsigned next = IDLE;
    if (state) {
        if (state == NET_NOT_YET || ticks() - since >= PAUSE)
            begin();
    } else {
        int rc = server_step(0);
        if (rc) {
            busy = ticks();
            forget();           /* it was about what somebody else wanted */
        }
        if (rc < 0) {           /* the network has taken our address back */
            server_close();
            state = rc;
            begin();
        }
        /* More comes at once, mostly: without sleeping it is faster. */
        next = ticks() - busy < SOON ? 0 : server_is_busy() ? SOON : IDLE;
    }
    if (is_new)
        redraw(w);
    is_new = 0;
    return next;
}

static void draw(struct window *w)
{
    int width = w->w - 2 * MARGIN;
    draw_paragraph(SMALL, MARGIN, 9, width, "To take files from this disk, or "
                   "to put new ones into its folder Downloads, open this "
                   "address in a browser on your computer:", 0);
    if (!state)
        draw_text_in(SYSTEM, MARGIN, 47, width, address, BLACK, CENTER);
    draw_text(SMALL, MARGIN, 68, "It works as long as this window is open.",
              BLACK);
    fill(MARGIN, LINE, width, 1, GREY);
    draw_text_in(SMALL, MARGIN, LINE + 9, width, last, BLACK, LEFT);
    if (reason)
        draw_paragraph(SMALL, MARGIN, LINE + (*last ? 20 : 9), width, reason,
                       0);
}

static void stop(struct window *w)
{
    (void)w;
    if (!state)
        server_close();
    is_open = 0;
}

static const struct window_kind kind = {
    .draw = draw, .run = run, .close = stop,
};

void open_share(void)
{
    if (raise_window(&kind) ||
        !open_window(&kind, "Share", WIDTH, HEIGHT, 0))
        return;
    is_open = 1;
    state = 1;                  /* it hasn't tried */
    begin();
}

int share_files(void)
{
    return is_open ? SERVER_FILES(VISITORS) : 0;
}
