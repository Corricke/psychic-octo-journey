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
#define LATER    5              /* ticks that nobody notices */
#define PAUSE    (5 * SECOND)   /* before it tries again */

static int is_open;
static int state;               /* 0 if it goes, or why not, */
static unsigned since;          /* and when that began */
static int has_cable;
static char address[48];
static char last[300];          /* what has happened, in one line, */
static const char *reason;      /* and why, or null */
static int is_new;              /* the window doesn't show it yet */

static void hear(const char *name, int what, const char *why)
{
    static const char *const words[] = {
        [IS_TAKEN] = "is being taken…", [WAS_TAKEN] = "was taken.",
        [WAS_NOT_TAKEN] = "was taken only in part.",
        [IS_COMING] = "is coming…", [HAS_COME] = "has come.",
        [HAS_NOT_COME] = "hasn't come.",
    };
    snprintf(last, sizeof(last), "“%s” %s", name, words[what]);
    reason = why;
    is_new = 1;
}

static void begin(void)
{
    static const struct server_news news = { .file = hear };
    int before = state;
    if (state != NET_NOT_YET)
        since = ticks();
    state = net_ready(since);
    if (!state && !server_address(address, 80))
        state = NET_NO_ROUTE;
    if (!state)
        state = server_open(80, VISITORS, &news);
    forget();                   /* this window says it in its own words */
    if (state != before)
        is_new = 1;
}

static unsigned run(struct window *w)
{
    static unsigned busy;       /* when there was something to do last */
    struct net_info info;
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
    }
    net_info(&info);
    if (is_new || has_cable != info.link)
        redraw(w);
    has_cable = info.link;
    is_new = 0;
    /* More comes at once, mostly: that is faster without sleeping. */
    return !state && ticks() - busy < 2 ? 0 : LATER;
}

static void draw(struct window *w)
{
    int width = w->w - 2 * MARGIN, y = 9;
    int why = state || has_cable ? state : NET_NO_CABLE;
    const char *what = "To take files from this disk, or to put new ones into "
        "its folder Downloads, open this address in a browser on your "
        "computer:";
    const char *below = "It works as long as this window is open.";
    char text[120];

    if (why == NET_NOT_YET) {
        what = "Waiting for the network…";
    } else if (why == NET_PORT_USED) {
        what = "The command “serve” in the Terminal does this already, for a "
            "browser on your computer at this address:";
        below = "When that ends, this window takes over.";
    } else if (why == NET_NO_ROUTE) {
        what = "Share can't work: its port couldn't be used when OctoOS was "
            "started. The terminal on your computer says more.";
    } else if (why) {
        snprintf(text, sizeof(text), "Share can't work: %s.", net_error(why));
        what = text;
    }
    if (why && why != NET_PORT_USED) {
        y = (w->h - draw_paragraph(SMALL, MARGIN, 0, width, what, 1)) / 2;
        draw_paragraph(SMALL, MARGIN, y, width, what, 0);
        return;
    }
    y += draw_paragraph(SMALL, MARGIN, y, width, what, 0) + 5;
    draw_text_in(SYSTEM, MARGIN, y, width, address, BLACK, CENTER);
    draw_text(SMALL, MARGIN, y + 21, below, BLACK);
    if (why)
        return;
    fill(MARGIN, LINE, width, 1, GREY);
    draw_text_in(SMALL, MARGIN, LINE + 9, width, last, BLACK, LEFT);
    if (reason)
        draw_paragraph(SMALL, MARGIN, LINE + 20, width, reason, 0);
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
    snprintf(last, sizeof(last), "Nobody has taken or put anything yet.");
    reason = 0;
    has_cable = 1;
    is_open = 1;
    state = 1;                  /* it hasn't tried */
    begin();
}

int share_files(void)
{
    return is_open ? SERVER_FILES(VISITORS) : 0;
}
