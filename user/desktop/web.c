#include "address.h"
#include "canvas.h"
#include "images.h"
#include "paper.h"
#include "print.h"
#include "../picture/picture.h"

/*
 * Web: simple pages in a window. What is in a page, and where, html.c knows,
 * address.c where a link leads, and images.c brings the pictures. Here are the
 * window, the files and requests that pages come from, and the way back.
 *
 * A page comes in pieces, in `run`, while everything else goes on. The one that
 * is shown stays until all of the source of the new one is there, and enough
 * lines of it to fill the window. If something is wrong, a page says so, and it
 * has the address that was asked for. A file that isn't a page can be saved,
 * which goes the same way.
 */

#define WIDTH    406            /* of a new window: enough for a whole picture
                                 * from Paint, also as a link */
#define HEIGHT   240
#define HEADER   23             /* with the line below it */
#define BUTTON_W 23             /* with the line beside it */
#define BAR      16             /* the header is so much wider than the page */
#define LINE     26             /* an arrow scrolls so far */
#define VISITS   30
#define PIECE    4096           /* bytes that are read at a time */
#define LONG     65536          /* bytes: this may take a moment */
#define SOON     5              /* ticks that nobody notices */
#define NOT_SOON 30
#define LATER    2              /* ticks: then more may have come */
#define MOST     9              /* files and connections of all windows, and one
                                 * more for a page from the disk, which soon
                                 * gives it back, as the first one with https
                                 * does with the list of those whom we trust.
                                 * The desktop can have 13, and others need
                                 * some */
#define FOR_PAGES 3             /* and so many of them aren't for pictures */
#define SAVED_IN "/Downloads"
#define SHOW_FOLDER "<p><form><button>Show the Folder</button></form>"

enum { BACK, FORWARD, HOME, RELOAD, BUTTONS };

/* What belongs to the top of the window: a place in the page, or -1, and how
 * far below the top of its line. */
struct goal {
    int place, below;
    int by_foot;                /* or how far below the foot of its letters:
                                 * there they stay when a picture comes into the
                                 * line and makes it higher */
};

struct visit {
    char *address;
    struct goal goal;           /* where it was when somebody left it */
    int is_remembered;          /* in the history */
};

enum what {
    PAGE,
    PROBLEM,                    /* no page: one of ours that says why, */
    NO_PAGE,                    /* or that has a button to save the file, */
    SAVING,                     /* or says that this goes on, */
    SAVED,                      /* or has one to show it, */
    ELSEWHERE                   /* or something else that isn't for Web */
};

struct web {
    struct page *page;          /* null if there is no memory for any */
    enum what what;
    enum source source;
    struct images images;       /* what comes for this page */
    int busy;                   /* it did so when the buttons were drawn: what
                                 * they show is what they do */
    struct visit visits[VISITS];
    int count, here;            /* here is -1 before the first one */
    struct goal goal;           /* to scroll there as soon as there are enough
                                 * lines. Until then, nothing is drawn */
    struct goal meant;          /* the last one, and how far that was: it stays
                                 * the same place when pictures come */
    int meant_at;
    int all;                    /* the page has all its lines */
    unsigned told;              /* when w->total was said to be so high */

    /* What comes. */
    struct {
        char *address;          /* null: nothing */
        int begun;              /* or it waits: others have too much open */
        struct page *page;      /* null as long as nobody knows what it is, and
                                 * for a file that is saved */
        enum what what;
        enum source source;
        int visit;              /* its number, or NEW */
        struct goal goal;       /* -1: where its address leads to */
        int fd;                 /* it is read from here, or -1, */
        struct http *http;      /* or from here, or null */
        int save;               /* it was asked for to be saved, */
        int out;                /* here, or -1, */
        char path[PATH_SIZE];   /* with this name */
        unsigned got, size;     /* bytes. The size is 0 if it isn't known */
        int refused;            /* the server hasn't got it, and its page says
                                 * so */
        unsigned since;
        int late;               /* so the header says how much there is, */
        unsigned told;          /* or was when it was drawn */
    } next;
    int wait;                   /* the page that is shown has to stay */
    enum { NO_PAPER, EACH_PICTURE, NEXT_SHEET } paper;  /* it is to be saved as
                                 * PDF, and needs these pictures now */
    int printed;                /* the sheets so far end at this height */

    enum { NOWHERE = -2, ADDRESS } typing;      /* or the number of a control */
    struct field field;         /* for that */
    int from, to;               /* what is selected */
    int held;                   /* the link that is pressed, or -1 */
    struct spot over;           /* what the mouse is over, and where that was
                                 * looked for */
    int x, y;
    unsigned arrived;           /* goes up with each page that is shown */
};
#define NEW        -1
#define LOOK_AGAIN -2           /* for x, which is -1 outside of the page */

/* For a moment: they would be too much for the stack. What comes and what is
 * drawn uses them, too, so they are lost when a dialog opens. The last one is
 * the path of a file. */
static char written[LINK_SIZE], whole[LINK_SIZE], on_disk[PATH_SIZE];
static struct dir_entry entry;

static char *copy_of(const char *s)
{
    size_t n = strlen(s) + 1;
    char *copy = malloc(n);
    if (copy)
        memcpy(copy, s, n);
    return copy;
}

/* ---- typing ------------------------------------------------------------- */

static const char *address_shown(const struct web *web)
{
    return web->here >= 0 ? web->visits[web->here].address : "";
}

/* What comes has its address in the header already, behind an arrow. */
static const char *address_now(const struct web *web)
{
    return web->next.address ? web->next.address : address_shown(web);
}

static struct rect address_place(const struct window *w)
{
    int x = BUTTONS * BUTTON_W + 4;
    return (struct rect){ x, 3, w->w + BAR - x - 4, HEADER - 7 };
}

static void redraw_address(struct window *w)
{
    struct rect r = address_place(w);
    redraw_header(w, &r);
}

/* A list to choose from can be the next one for the keys, too. */
static int has_field(const struct web *web)
{
    return web->typing == ADDRESS ||
           (web->typing >= 0 &&
            html_control(web->page, web->typing)->kind == FIELD);
}

/* The field, where it is now. */
static struct field *field_now(const struct window *w)
{
    struct web *web = w->data;
    if (web->typing >= 0) {
        struct rect r = html_rect(web->page, web->typing);
        web->field.r = (struct rect){ r.x + 3, r.y + 1, r.w - 6, r.h - 2 };
    } else {
        web->field.r = address_place(w);
    }
    return &web->field;
}

static void redraw_field(struct window *w)
{
    const struct web *web = w->data;
    struct rect r;
    if (web->typing == NOWHERE)
        return;
    r = has_field(web) ? field_now(w)->r : html_rect(web->page, web->typing);
    if (web->typing == ADDRESS)
        redraw_header(w, &r);
    else
        redraw_part(w, r.x, r.y, r.w, r.h);
}

/* What has been typed in the page stays there. */
static void stop_typing(struct window *w)
{
    struct web *web = w->data;
    redraw_field(w);
    if (web->typing >= 0 && has_field(web))
        html_type(web->page, web->typing, web->field.text);
    web->typing = NOWHERE;
}

/* In the address, or in a control of the page. */
static void start_typing(struct window *w, int where)
{
    struct web *web = w->data;
    stop_typing(w);
    web->typing = where;
    if (!has_field(web)) {
        redraw_field(w);
        return;
    }
    struct rect r = field_now(w)->r;
    field_init(&web->field, SMALL, &r, where == ADDRESS ? address_now(web) :
               html_control(web->page, where)->value, FIELD_SIZE);
    web->field.in_header = where == ADDRESS;
    caret_now();
    redraw_field(w);
}

/* ---- the page and its place --------------------------------------------- */

static struct goal goal_now(const struct window *w)
{
    const struct web *web = w->data;
    struct goal g = web->goal;
    if (g.place < 0 && web->page) {
        g.place = html_place(web->page, w->scroll);
        g.below = w->scroll - html_top_of(web->page, g.place);
        g.by_foot = 0;
    }
    return g;
}

/* Where an address leads to in its page. */
static struct goal goal_of(const struct page *p, const char *address)
{
    const char *name = strchr(address, '#');
    struct goal g = { 0, -8, 0 };
    if (name && (g.place = html_name(p, name + 1)) < 0) {
        decode(whole, name + 1);
        g.place = max(html_name(p, whole), 0);
    }
    return g;
}

/* How far to scroll for it, or -1 as long as there aren't enough lines. */
static int height_of(const struct page *p, const struct goal *g, int h,
                     int all)
{
    int top = g->by_foot ? html_foot_of(p, g->place)
                         : html_top_of(p, g->place);
    int y = max(top + g->below, 0);
    if (top < 0 || (!all && html_height(p) < top + g->below + h))
        return -1;
    /* That was in a large picture, which isn't there yet: it has to be seen, or
     * it would never come. */
    if (g->below > 0 && html_place(p, y) != html_place(p, top))
        y = max(html_end_of(p, g->place) - 1, top);
    return y;
}

static void to_goal(struct window *w)
{
    struct web *web = w->data;
    int y = web->goal.place < 0 ? -1
            : height_of(web->page, &web->goal, w->h,
                        web->all || html_has_old(web->page));
    if (y < 0)
        return;
    web->meant = web->goal;
    web->goal.place = -1;
    web->x = LOOK_AGAIN;
    set_total(w, html_height(web->page));
    scroll_to(w, y);
    web->meant_at = w->scroll;
    redraw(w);
}

/* When pictures come, what somebody reads stays where it is. At the top of a
 * page, that is the top. */
static struct goal reading_now(const struct window *w)
{
    const struct web *web = w->data;
    struct goal g = goal_now(w);
    if (web->goal.place >= 0 || !web->page)
        return g;
    if (web->meant.place >= 0 && w->scroll == web->meant_at)
        return web->meant;
    if (w->scroll > 0) {
        g.place = html_text_at(web->page, w->scroll, w->scroll + w->h,
                               &g.by_foot);
        g.below = w->scroll - (g.by_foot ? html_foot_of(web->page, g.place)
                                         : html_top_of(web->page, g.place));
    }
    return g;
}

/* The title of the page that is shown, or else a name. */
static void page_title(const struct web *web, char title[NAME_SIZE])
{
    const char *s = web->page ? html_title(web->page) : "";
    if (*s)
        snprintf(title, NAME_SIZE, "%s", s);
    else
        name_in(title, address_shown(web));
}

static void show_title(struct window *w)
{
    char title[NAME_SIZE];
    page_title(w->data, title);
    set_title(w, title);
}

/* The page that is shown is given up, perhaps for another one. Who waits for
 * the mouse in it sees that by `arrived`. */
static void drop_page(struct web *web)
{
    images_end(&web->images);
    html_free(web->page);
    web->page = 0;
    if (web->typing >= 0)
        web->typing = NOWHERE;
    web->from = web->to = web->busy = 0;
    web->goal.place = web->held = web->over.link = web->over.control = -1;
    web->meant.place = -1;
    web->x = LOOK_AGAIN;
    web->arrived++;
}

/* ---- where a page comes from -------------------------------------------- */

static int is_reading(const struct web *web)
{
    return web->next.fd >= 0 || web->next.http;
}

/* Of a file that isn't complete, nothing stays. */
static void stop_reading(struct web *web)
{
    if (web->next.fd >= 0)
        close(web->next.fd);
    if (web->next.out >= 0)
        discard(web->next.out);
    http_close(web->next.http);
    web->next.fd = web->next.out = -1;
    web->next.http = 0;
}

/* What is in a file is lost if something else is loaded, or if the window is
 * closed. */
static int may_stop(struct window *w)
{
    const struct web *web = w->data;
    char text[NAME_SIZE + 60];
    if (web->next.out < 0)
        return 1;
    snprintf(text, sizeof(text), "“%s” isn't complete yet. Stop saving it?",
             name_of(web->next.path));
    return ask(CAUTION, text, "Cancel|Stop") == 1;
}

/* A page of our own. In its text, % and $ stand for the other two, which may
 * have anything in them. */
static struct page *page_about(const struct window *w, const char *title,
                               const char *html, const char *percent,
                               const char *dollar)
{
    const char *parts[] = { "<title>^</title><h1>^</h1><p>", html }, *part;
    int n;
    struct page *p = html_new(SOURCE_HTML);
    if (!p)
        return 0;
    html_width(p, w->w);
    for (int i = 0; i < 2; i++) {
        for (const char *s = parts[i]; *s; s++) {
            const char *text = *s == '^' ? title : *s == '%' ? percent :
                               *s == '$' ? dollar : 0;
            if (!text)
                html_add(p, s, 1);
            while (text && (part = next_escaped(&text, &n)))
                html_add(p, part, n);
        }
    }
    html_end(p, 0);
    return p;
}

/* It comes in the place of what should have come. */
static void show_instead(struct window *w, enum what what, struct page *p)
{
    struct web *web = w->data;
    stop_reading(web);
    html_free(web->next.page);
    web->next.page = p;
    web->next.what = what;
}

static void problem(struct window *w, const char *title, const char *html,
                    const char *percent, const char *dollar)
{
    show_instead(w, PROBLEM, page_about(w, title, html, percent, dollar));
}

/* So many bytes. To http.c, all that is more than this is the same. */
static void show_size(char text[24], unsigned bytes)
{
    if (bytes < 0xFFFFFFFE)
        size_text(text, in_kib(bytes));
    else
        snprintf(text, 24, "more than 4 GB");
}

/* A file is coming that can be saved, or that is being saved. */
static struct page *page_about_file(const struct window *w, int saving)
{
    const struct web *web = w->data;
    const struct http_info *info = http_info(web->next.http);
    char name[NAME_SIZE], size[24], more[30] = "";
    name_in(name, web->next.address);
    show_size(size, web->next.size);
    if (web->next.size)
        snprintf(more, sizeof(more), " (%s)", size);
    return saving
           ? page_about(w, "The file is being saved", "“%”$ is on its way to "
                        "the folder Downloads. The button beside the address "
                        "stops it.", name_of(web->next.path), more)
           : web->next.source == SOURCE_PICTURE
           ? page_about(w, "This picture is too large", "“%”$ is too large to "
                        "be shown. It can be saved in the folder Downloads."
                        "<p><form><button>Save</button></form>", name, more)
           : starts(info->type, "image/")
           ? page_about(w, "This picture can't be shown", "“%”$ can't be "
                        "shown. OctoOS only knows .gif, .png, .jpg and .bmp. "
                        "It can be saved in the folder Downloads.<p><form>"
                        "<button>Save</button></form>", name, more)
           : page_about(w, "This isn't a page", "“%”$ isn't a page. It can be "
                        "saved in the folder Downloads.<p><form><button>Save"
                        "</button></form>", name, more);
}

/* The page that is shown was about a file, too: this one takes its place. */
static void change_to(struct window *w, enum what what, struct page *p)
{
    struct web *web = w->data;
    enum page_state state = HTML_FAILED;
    while (p && (state = html_work(p)) == HTML_WORKS)
        ;
    if (state == HTML_FAILED) {
        html_free(p);
        p = 0;
    }
    drop_page(web);
    web->page = p;
    web->what = what;
    web->source = SOURCE_HTML;
    web->all = 1;
    show_title(w);
    scroll_to(w, 0);
    set_total(w, p ? html_height(p) : w->h);
    redraw(w);
}

/* The page that is shown stays, and has its address again. */
static void stop(struct window *w)
{
    struct web *web = w->data;
    if (web->next.out >= 0)
        change_to(w, NO_PAGE, page_about_file(w, 0));
    stop_reading(web);
    html_free(web->next.page);
    free(web->next.address);
    web->next.page = 0;
    web->next.address = 0;
    redraw(w);
}

/* ---- from the disk ------------------------------------------------------ */

/* This file isn't a page, but there is one about it. */
static int is_history(const char *address)
{
    return path_of(on_disk, address) && same_path(on_disk, HISTORY);
}

static void cannot_read(struct window *w)
{
    problem(w, "This page can't be read", "“%” can't be read. $",
            address_now(w->data), kernel_says());
}

static void open_file(struct window *w)
{
    static char folder[PATH_SIZE];
    struct web *web = w->data;
    int known = path_of(on_disk, web->next.address);
    if (known && folder_exists(on_disk) == 1) {
        show_instead(w, ELSEWHERE, page_about(
            w, "This is a folder", "“%” is a folder, not a page." SHOW_FOLDER,
            on_disk, 0));
        return;
    }
    if (known && is_history(web->next.address)) {
        if ((web->next.page = history_page()))
            html_width(web->next.page, w->w);
        return;
    }
    folder_around(folder, on_disk);
    known = known && folder_exists(folder) != 0;
    forget();
    int fd = web->next.fd = known ? open(on_disk, O_TRY) : E_MISSING;
    if (fd == E_MISSING && same_path(on_disk, START)) {
        problem(w, "There is no start page", "“%” isn't there. All other "
                "pages can still be opened: click on the line above, type an "
                "address, and press Enter.", START, 0);
        return;
    }
    if (fd == E_MISSING) {
        problem(w, "There is no such page", "“%” isn't on the disk. Is its "
                "name spelled right? It can be changed above.",
                web->next.address, 0);
        return;
    }
    if (fd < 0) {
        cannot_read(w);
        return;
    }
    int kind = kind_by_name(on_disk);
    if (kind != WEB_FILE && kind != PICTURE_FILE && kind != WEB_PICTURE)
        kind = kind_by_look(on_disk);
    web->next.source = kind == WEB_FILE ? SOURCE_HTML :
                       kind == PICTURE_FILE || kind == WEB_PICTURE
                       ? SOURCE_PICTURE : SOURCE_TEXT;
    if (web->next.source == SOURCE_TEXT && kind != TEXT_FILE &&
        kind != BASIC_FILE) {
        problem(w, "This isn't a page", "“%” is neither a page nor a text.",
                name_of(on_disk), 0);
        return;
    }
    if (look_up(on_disk, &entry))
        web->next.size = entry.size;
    if (web->next.source == SOURCE_PICTURE && web->next.size > PICTURE_MOST) {
        problem(w, "This picture is too large", "“%” is too large to be "
                "shown.", name_of(on_disk), 0);
        return;
    }
    if (!(web->next.page = html_new(web->next.source))) {
        stop_reading(web);
        return;
    }
    html_width(web->next.page, w->w);
    html_size(web->next.page, web->next.size);
}

/* ---- from the network --------------------------------------------------- */

/* What follows "http://" or "https://", if all of that is there. */
static const char *site_in(const char *address)
{
    address += length_until(address, ":") + 1;
    while (*address == '/')
        address++;
    return address;
}

/* Can there be a computer with the name that is in this address? It is in
 * `whole` then, as somebody has written it. */
static int is_site(const char *address)
{
    snprintf(whole, sizeof(whole), "%s", site_in(address));
    whole[length_until(whole, "/?#")] = '\0';
    return !url_join(written, 0, whole);
}

/* It has failed, and perhaps no site was meant: somebody may have forgotten the
 * slash before the path of a file. */
static void no_site(struct window *w, const char *title, const char *html,
                    const char *percent)
{
    static char text[HOST_MAX + 400];
    const struct web *web = w->data;
    /* "/web/cats.html", or "/web/" where nobody has typed that slash. */
    snprintf(written, sizeof(written), "/%s", site_in(web->next.address));
    int host = 1 + length_until(written + 1, "/:");
    if (written[host] && !written[host + 1])
        written[host] = '\0';
    int there = path_of(on_disk, written) && look_up(on_disk, &entry);
    if (!there)
        written[host] = '\0';
    snprintf(text, sizeof(text), "%s%s", html,
             there ? "<p>On this disk there is <a href=\"$\">$</a>." :
             !strchr(written, '.') || kind_by_name(written) == WEB_FILE
             ? "<p>A page on this disk begins with a slash, such as "
               "/web/start.html." : "");
    problem(w, title, text, percent, written);
}

/* A site may answer only to https, or only to http: the same address with the
 * other one can be tried in its place. It is in `whole` then. Not if there is a
 * port, which is only for one of the two. */
static int has_other_way(const char *address)
{
    const char *site = site_in(address);
    snprintf(whole, sizeof(whole), "%s://%s",
             starts(address, "https:") ? "http" : "https", site);
    return site[length_until(site, ":/")] == '/' &&
           strlen(address) < sizeof(whole) - 2;
}

/* The server may have sent us somewhere else. The place in the page stays.
 * Returns 0 if there is no memory for the address. */
static int set_address(struct window *w, const char *url)
{
    struct web *web = w->data;
    const char *address = web->next.address;
    int n = length_until(address, "#");
    if ((int)strlen(url) == n && memcmp(url, address, (size_t)n) == 0)
        return 1;
    snprintf(whole, sizeof(whole), "%s%s", url, address + n);
    char *copy = copy_of(whole);
    if (!copy)
        return 0;
    free(web->next.address);
    web->next.address = copy;
    redraw_address(w);
    return 1;
}

static void cannot_save(struct window *w, const char *why)
{
    const struct web *web = w->data;
    problem(w, "The file can't be saved", "“%” can't be saved.<p>$",
            name_of(web->next.path), why);
}

/* The request has failed. The reason can begin with the name of the computer,
 * which stays as it is; otherwise it is made a sentence. */
static void lose(struct window *w)
{
    static char why[HOST_MAX + 260], text[HOST_MAX + 400];
    static const char clock[] = " by this computer's clock).";
    static const char offer[] = "<p>Perhaps it %s encryption: "
                                "<a href=\"$\">$</a>";
    char more[80] = "";
    struct web *web = w->data;
    enum tls_trouble trouble = http_trouble(web->next.http);
    const char *url = http_url(web->next.http);
    int moved = !same_page(url, web->next.address), host = 0;
    if (*url)                           /* it is that one that has failed */
        set_address(w, url);
    const char *address = web->next.address;
    int safe = starts(address, "https:") != 0;
    /* The site itself knows best where to go. */
    int other = !moved && has_other_way(address);
    snprintf(why, sizeof(why), "%s.", http_error(web->next.http));
    while (why[host] && !(why[host] == ':' && why[host + 1] == ' '))
        host++;
    if (!why[host] && why[0] >= 'a' && why[0] <= 'z')
        why[0] = (char)(why[0] - 'a' + 'A');

    if (trouble == TLS_NO_MEMORY && !web->next.page && web->next.out < 0) {
        stop_reading(web);              /* `come` tries it without the old page,
                                         * or says so */
    } else if (trouble == TLS_UNPROVEN) {
        int n = (int)strlen(why) - (int)sizeof(clock) + 1;
        snprintf(text, sizeof(text), "%%%s<p>Somebody could be in between, and "
                 "read or change what is sent. So Web doesn't show “$”."
                 "<p>Often its owner has only forgotten something: try it "
                 "again in some days.", n > 0 && strcmp(why + n, clock) == 0
                 ? " If that isn't today, this clock is wrong, and not the "
                   "site." : "");
        problem(w, "This site can't prove who it is", text, why, address);
    } else if (web->next.out >= 0 && trouble == TLS_CUT) {
        cannot_save(w, why);            /* perhaps all of it is there */
    } else if (web->next.out >= 0) {
        problem(w, "The file isn't complete", "The rest of “%” hasn't come, so "
                "nothing of it was saved.<p>$", name_of(web->next.path), why);
    } else if (web->next.page) {        /* what there is can be read */
        snprintf(text, sizeof(text), "%s %s", trouble == TLS_CUT
                 ? "Perhaps there is more of this page."
                 : "The rest of this page hasn't come.", why);
        stop_reading(web);
        html_end(web->next.page, text);
    } else if (why[host] && starts(why + host + 2, net_error(NET_NO_NAME))) {
        why[host] = '\0';
        no_site(w, "There is no such site", "There is no computer called “%”. "
                "Is its name spelled right? It can be changed above.", why);
    } else if (why[host] && starts(why + host + 2, net_error(NET_REFUSED))) {
        why[host] = '\0';
        if (other)
            snprintf(more, sizeof(more), offer, safe ? "has one without"
                                                     : "has one with");
        snprintf(text, sizeof(text), "The computer “%%” is there, but it has "
                 "no web server at this address.%s", more);
        problem(w, "There is no web server", text, why, whole);
    } else if (other && (trouble == TLS_FOREIGN ||
                         /* (What net_error says can also be about a cable.) */
                         (!safe && why[host] &&
                          strcmp(why + host, ": no answer.") == 0))) {
        snprintf(more, sizeof(more), offer, trouble == TLS_FOREIGN
                                            ? "works without" : "answers with");
        snprintf(text, sizeof(text), "“%%” can't be loaded.<p>%s%s", why,
                 more);
        problem(w, "This page can't be loaded", text, address, whole);
    } else if (!is_site(address)) {
        no_site(w, "There is no such site", "“%” can't be the name of a site. "
                "Such names look like example.com, without spaces. It can be "
                "changed above.", *whole ? whole : address);
    } else {
        snprintf(text, sizeof(text), "“%%” can't be loaded.<p>%s", why);
        no_site(w, "This page can't be loaded", text, address);
    }
}

/* Does another window save something under this name? */
static int is_coming(const struct window *me, const char *path)
{
    for (const struct window *w = windows; w; w = w->below) {
        const struct web *web = w->data;
        if (w != me && w->kind == me->kind && web->next.out >= 0 &&
            same_path(web->next.path, path))
            return 1;
    }
    return 0;
}

/* A new file for what comes. */
static void begin_saving(struct window *w)
{
    struct web *web = w->data;
    char name[NAME_SIZE], number[12] = "", *path = web->next.path;
    int ok, n = 2;
    name_in(name, web->next.address);
    snprintf(path, PATH_SIZE, "%s/%s", SAVED_IN, name);
    if (folder_exists(SAVED_IN) == 0 && !make_folder(SAVED_IN)) {
        problem(w, "The file can't be saved", "There can't be a folder "
                "Downloads for it.<p>$", 0, why());
        return;
    }
    while ((ok = new_path(path, SAVED_IN, name, number, 0)) &&
           is_coming(w, path))
        snprintf(number, sizeof(number), " %d", n++);
    if (!ok) {
        cannot_save(w, why());
        return;
    }
    if (web->next.size / 1024 > machine.disk_free) {
        cannot_save(w, "There isn't enough room for it on the disk.");
        return;
    }
    forget();
    if ((web->next.out = open(path, O_WRONLY)) < 0)
        cannot_save(w, kernel_says());
    else
        change_to(w, SAVING, page_about_file(w, 1));
}

static void save_piece(struct window *w, const char *bytes, int n)
{
    struct web *web = w->data;
    char size[24];
    forget();
    if (n > 0 && write(web->next.out, bytes, n) == n)
        return;
    /* Somebody may have made another one of this name meanwhile. */
    int there = n > 0 ? E_MISSING : open(web->next.path, O_TRY);
    if (there >= 0)
        close(there);
    if (there != E_MISSING) {
        cannot_save(w, "There is something of that name already.");
        return;
    }
    /* If it couldn't be written, this says why. */
    int ok = close(web->next.out) == 0;
    web->next.out = -1;
    if (!ok) {
        cannot_save(w, kernel_says());
        return;
    }
    show_size(size, web->next.got);
    show_instead(w, SAVED, page_about(
        w, "The file is saved", "“%” ($) is in the folder Downloads now."
        SHOW_FOLDER, name_of(web->next.path), size));
}

/* What is it, by its type, or if the server doesn't tell, by how it begins? */
enum format { HTML, TEXT, OTHER };
static enum format format_of(const char *type, const char *s, int n)
{
    static const char *const known[] = {
        "text/html", "application/xhtml", "text/", "application/json",
        "application/xml", "application/javascript", "application/rss",
        "application/atom",
    };
    for (int i = 0; i < (int)(sizeof(known) / sizeof(known[0])); i++)
        if (starts(type, known[i]))
            return i < 2 ? HTML : TEXT;
    if (*type)
        return OTHER;
    for (int i = 0; i < n; i++)
        if (!s[i])
            return OTHER;
    int mark = utf8_mark(s, (uint32_t)n);
    s += mark;
    n -= mark;
    while (n > 0 && (*s == ' ' || *s == '\n' || *s == '\r' || *s == '\t'))
        s++, n--;
    return n > 0 && *s == '<' ? HTML : TEXT;
}

/* Whatever the server calls it. */
static int is_picture(const char *bytes, int n)
{
    int w, h;
    return picture_kind(bytes, n) && picture_size(bytes, n, &w, &h) >= 0;
}

/* The head of the answer has come, and the first bytes of the data. Returns 0
 * if there is a page of our own instead. */
static int begin(struct window *w, const char *bytes, int n)
{
    struct web *web = w->data;
    const struct http_info *info = http_info(web->next.http);
    enum format format = format_of(info->type, bytes, n);
    char text[sizeof(info->reason)];
    if (!set_address(w, info->url)) {
        stop_reading(web);
        return 0;
    }
    const char *address = web->next.address;
    web->next.size = info->length;
    web->next.refused = info->status >= 400;
    if (format != HTML && info->status < 300 && is_picture(bytes, n))
        web->next.source = SOURCE_PICTURE;
    else
        web->next.source = format == TEXT ? SOURCE_TEXT : SOURCE_HTML;
    int is_page = (format != OTHER || web->next.source == SOURCE_PICTURE) &&
                  !info->packed && n > 0;
    if (info->status >= 300 && !is_page) {
        snprintf(text, sizeof(text), "%s", info->reason);
        problem(w, info->status == 404 || info->status == 410
                ? "There is no such page" : "This page can't be loaded",
                "“%” can't be loaded.<p>The server says: $", address, text);
    } else if (web->next.save && info->status < 300) {
        begin_saving(w);
        return web->next.out >= 0;
    } else if (n == 0) {
        problem(w, "This page is empty", "There is nothing in “%”.", address,
                0);
    } else if ((format == OTHER && web->next.source != SOURCE_PICTURE) ||
               (web->next.source == SOURCE_PICTURE &&
                info->length > PICTURE_MOST)) {
        show_instead(w, NO_PAGE, page_about_file(w, 0));
    } else if (!is_page) {
        problem(w, "This page can't be shown", "“%” is compressed, and OctoOS "
                "can't read that.", address, 0);
    } else if (!(web->next.page = html_new(web->next.source))) {
        stop_reading(web);
    } else {
        const char *letters = info->type;
        while (*letters && !starts(letters, "charset="))
            letters++;
        if (*letters)
            html_charset(web->next.page, letters);
        html_size(web->next.page, info->length);
        html_width(web->next.page, w->w);
        return 1;
    }
    return 0;
}

/* ---- loading ------------------------------------------------------------ */

/* What all windows have open, now or soon, and Share as well. */
static int in_use(const struct window *me)
{
    int n = share_files();
    for (const struct window *w = windows; w; w = w->below) {
        const struct web *web = w->data;
        if (w->kind != me->kind)
            continue;
        n += images_open(&web->images);
        if (is_reading(web))
            n += 1 + web->next.save;
    }
    return n;
}

/* A page is more important than any picture. 0 if none can wait. */
static int pictures_give_way(const struct window *me)
{
    for (const struct window *w = windows; w; w = w->below) {
        struct web *web = w->data;
        if (w->kind == me->kind && images_give_way(&web->images))
            return 1;
    }
    return 0;
}

/* `come` begins with it, when it is its turn. */
static void begin_later(struct web *web)
{
    web->next.begun = web->next.late = web->next.refused = 0;
    web->next.got = web->next.told = web->next.size = 0;
    web->next.what = PAGE;
    web->next.source = SOURCE_HTML;
    web->next.since = ticks();
}

static void open_next(struct window *w)
{
    struct web *web = w->data;
    const char *address = web->next.address;
    web->next.begun = 1;
    if (address[0] == '/')
        open_file(w);
    else if (url_scheme(address) && !starts(address, "http:") &&
             !starts(address, "https:"))
        problem(w, "This isn't for Web", "Web only knows addresses that begin "
                "with http:// or https:// and files on the disk, such as "
                "/web/start.html. “%” is neither. It can be changed above.",
                address, 0);
    else
        web->next.http = http_open(address);
}

/* There may be enough memory for the new page without the one that is
 * shown. */
static void open_again(struct window *w)
{
    struct web *web = w->data;
    web->visits[web->here].goal = reading_now(w);
    drop_page(web);
    html_free(web->next.page);
    web->next.page = 0;
    stop_reading(web);
    begin_later(web);
    set_total(w, w->h);
    redraw(w);
}

/* Begin to load a page, or a file to be saved. */
static void load(struct window *w, const char *address, int visit,
                 struct goal goal, int save)
{
    struct web *web = w->data;
    char *copy = copy_of(address);
    if (web->typing == ADDRESS)
        stop_typing(w);
    if (!may_stop(w)) {
        free(copy);
        return;
    }
    stop(w);
    if (!copy) {
        complain("There isn't enough memory for another page.");
        return;
    }
    web->next.address = copy;
    web->next.visit = visit;
    web->next.goal = goal;
    web->next.save = save;
    begin_later(web);
    images_pause(&web->images, 0);
    redraw(w);
}

/* After what is shown now, forget what somebody has been to before going
 * back. */
static void add_visit(struct web *web, char *address, int is_remembered)
{
    while (web->count > web->here + 1)
        free(web->visits[--web->count].address);
    if (web->count == VISITS) {
        free(web->visits[0].address);
        memmove(web->visits, web->visits + 1,
                --web->count * sizeof(web->visits[0]));
    }
    web->here = web->count++;
    web->visits[web->here] = (struct visit){
        address, { 0, -8, 0 }, is_remembered
    };
}

/* Has the page that is shown come encrypted, from a site that has proved who it
 * is? */
static int is_safe(const struct web *web)
{
    return web->page && web->what == PAGE &&
           starts(address_shown(web), "https:");
}

/* A page from the network has arrived. Going back to one, or loading it once
 * more, doesn't count; but it may not have worked before. */
static void remember(struct web *web)
{
    struct visit *visit = &web->visits[web->here];
    char title[NAME_SIZE];
    if (!web->page || web->what != PAGE || web->next.refused ||
        visit->address[0] == '/' || visit->is_remembered)
        return;
    page_title(web, title);
    remember_page(title, visit->address);
    visit->is_remembered = 1;
}

/* There is enough of the new page to show it, or no memory for any. */
static void arrive(struct window *w, int all)
{
    struct web *web = w->data;
    if (web->page && web->next.visit != web->here)
        web->visits[web->here].goal = reading_now(w);
    drop_page(web);
    stop_reading(web);                  /* no more of it can be shown */
    web->page = web->next.page;
    web->what = web->next.what;
    web->source = web->next.source;
    web->next.page = 0;
    if (web->next.visit == NEW) {
        add_visit(web, web->next.address, 0);
    } else {
        web->here = web->next.visit;
        free(web->visits[web->here].address);
        web->visits[web->here].address = web->next.address;
    }
    web->next.address = 0;
    web->goal = web->next.goal;
    web->all = all;
    web->told = ticks();

    show_title(w);
    w->scroll = 0;
    if (web->page && web->what == PAGE)
        images_begin(&web->images, web->page, is_safe(web));
    if (web->page)
        to_goal(w);
    else
        web->goal.place = -1;
    redraw(w);
    remember(web);
}

/* The next bytes of what comes. Returns 0 if there are none yet. */
static int read_some(struct window *w)
{
    static char bytes[PIECE];
    struct web *web = w->data;
    int n = web->next.http ? http_read(web->next.http, bytes, PIECE)
                           : read(web->next.fd, bytes, PIECE);
    if (n == HTTP_LATER && web->next.http)  /* or it is busy with encryption */
        return http_wants(web->next.http) == HTTP_BUSY;
    if (n < 0 && web->next.http) {
        lose(w);
    } else if (n < 0) {
        cannot_read(w);
    } else if (web->next.page || web->next.out >= 0 || begin(w, bytes, n)) {
        web->next.got += (unsigned)n;
        if (web->next.out >= 0) {
            save_piece(w, bytes, n);
        } else if (!html_add(web->next.page, bytes, n) || n == 0) {
            stop_reading(web);
            html_end(web->next.page, 0);
        }
    }
    return 1;
}

/* Some more of it. Returns in how many ticks there can be more. */
static unsigned come(struct window *w)
{
    struct web *web = w->data;
    if (!web->next.begun && in_use(w) + web->next.save >=
                            MOST + (web->next.address[0] == '/'))
        return pictures_give_way(w) ? 0 : LATER;
    if (!web->next.begun)
        open_next(w);
    int more = !is_reading(web) || read_some(w);
    struct page *p = web->next.page;
    if (!p && is_reading(web))
        return more ? 0 : LATER;
    enum page_state state = p ? html_work(p) : HTML_FAILED;
    if (state == HTML_WAITS)
        return more ? 0 : LATER;
    if (web->page && web->next.what == PAGE &&
        (state == HTML_FAILED || html_is_short(p))) {
        open_again(w);
        return 0;
    }
    if (state == HTML_FAILED) {
        int some = p != 0;
        html_free(p);                   /* to say so takes memory, too */
        web->next.page = 0;
        if (web->next.what == PAGE) {
            int is_picture = web->next.source == SOURCE_PICTURE;
            problem(w, !some ? is_picture ? "This picture can't be loaded"
                                          : "This page can't be loaded"
                       : is_picture ? "This picture is too large"
                                    : "This page is too large", some
                    ? "“%” needs more memory than there is."
                    : "There isn't enough memory to load “%”.",
                    address_now(web), 0);
            return 0;
        }
    } else if (!html_height(p)) {       /* it hasn't been read yet */
        return 0;
    } else {
        if (web->next.goal.place < 0)
            web->next.goal = goal_of(p, web->next.address);
        if (state != HTML_READY &&
            height_of(p, &web->next.goal, w->h, 0) < 0)
            return 0;
    }
    arrive(w, state == HTML_READY);
    return 0;
}

/* A few more lines of the page that is shown. Returns in how many ticks there
 * is more to do: FOREVER if it has all of them. */
static unsigned go_on(struct window *w)
{
    struct web *web = w->data;
    struct page *p = web->page;
    struct goal here = { -1, 0, 0 };
    int x, y;
    if (p && web->all && html_is_changed(p)) {
        html_again(p);
        web->all = 0;
    }
    if (!p || (web->all && web->goal.place < 0))
        return FOREVER;
    /* As long as they are made again for the pictures, the old ones are there,
     * unless that needs too much memory. */
    int had_old = html_has_old(p);
    if (had_old) {
        to_goal(w);
        here = reading_now(w);
    }
    enum page_state state = web->all ? HTML_READY : html_work(p);
    if (state == HTML_FAILED) {         /* not even for a few lines */
        drop_page(web);
        set_total(w, w->h);
        redraw(w);
        return FOREVER;
    }
    web->all = state == HTML_READY;
    if (had_old) {
        if (html_has_old(p) && !web->all)
            return 0;
        if (html_has_old(p) && w == active && mouse_in(w, &x, &y)) {
            web->all = 0;               /* nothing moves away from the mouse
                                         * while its button is down */
            return LATER;
        }
        if (html_has_old(p))
            html_replace(p);
        web->goal = here;
    }
    if (web->goal.place >= 0) {
        to_goal(w);
    } else if (web->all || ticks() - web->told > NOT_SOON) {
        web->told = ticks();            /* that draws all of it */
        set_total(w, html_height(p));
    }
    return 0;
}

/* Where the links of the page begin. */
static const char *base_of(const struct web *web)
{
    static char base[LINK_SIZE];
    const char *own = html_base(web->page);
    if (web->what != PAGE)      /* one of ours, about any address */
        return START;
    return *own && join_address(base, address_shown(web), own)
           ? base : address_shown(web);
}

/* ---- pictures ----------------------------------------------------------- */

static struct rect button_place(int i)
{
    return (struct rect){ i * BUTTON_W, 0, BUTTON_W - 1, HEADER - 1 };
}

/* Is there something to stop? */
static int is_busy(const struct web *web)
{
    return web->next.address || web->busy;
}

#define NARROWEST (PAPER_W * 4 / 5)     /* nothing gets larger than by a
                                         * quarter */

/* The size of the paper, in dots of this page. */
static int sheet_width(const struct window *w)
{
    return max(w->w, NARROWEST);
}

static int sheet_height(const struct window *w)
{
    return PAPER_H * sheet_width(w) / PAPER_W;
}

/* The next sheet that it goes on is for what lies from *top to here. If there is
 * nothing more, *top is -1. */
static int sheet_end(const struct window *w, int *top)
{
    const struct web *web = w->data;
    *top = html_page_start(web->page, web->printed);
    return *top < 0 ? -1 : html_page_end(web->page, *top,
                                         sheet_height(w) - 2 * OVER);
}

/* All that is in the window and as much again below it, or what the paper needs.
 * Returns in how many ticks there is more to do. */
static unsigned bring_pictures(struct window *w)
{
    struct web *web = w->data;
    if (!web->images.page || web->goal.place >= 0)
        return FOREVER;
    int top = w->scroll, bottom = top + 2 * w->h;
    if (web->paper)
        bottom = web->paper == EACH_PICTURE ? EACH_ONCE : sheet_end(w, &top);
    unsigned next = images_work(&web->images, base_of(web), top, bottom,
                                web->next.address && !web->paper ? NOT_NOW
                                : MOST - FOR_PAGES - in_use(w));
    if (web->images.arrived)
        redraw_part(w, 0, w->scroll, w->w, w->h);
    web->images.arrived = 0;
    if (web->source == SOURCE_PICTURE && web->images.problem && !web->wait) {
        char name[NAME_SIZE];
        const char *problem = web->images.problem;
        name_in(name, address_shown(web));
        drop_page(web);                 /* first, as it may be large */
        change_to(w, PROBLEM, page_about(w, "This picture can't be shown",
                                         "“%” $", name, problem));
    }
    if (web->busy != images_busy(&web->images)) {
        struct rect r = button_place(RELOAD);
        web->busy = !web->busy;
        redraw_header(w, &r);
    }
    return web->page && html_is_changed(web->page) && !web->wait ? 0 : next;
}

/* ---- going somewhere ---------------------------------------------------- */

static const struct goal anywhere = { -1, 0, 0 };

/* Is this only another place in the page that is shown? */
static int is_here(const struct web *web, const char *address)
{
    return web->page && web->what == PAGE && !web->next.address &&
           same_page(address, address_shown(web));
}

static void go(struct window *w, const char *address)
{
    struct web *web = w->data;
    char *copy;
    if (is_here(web, address) && strchr(address, '#') &&
        (copy = copy_of(address))) {
        web->visits[web->here].goal = reading_now(w);
        add_visit(web, copy, web->visits[web->here].is_remembered);
        web->goal = goal_of(web->page, copy);
        redraw(w);
        return;
    }
    int same = web->here >= 0 && strcmp(address, address_shown(web)) == 0;
    load(w, address, same ? web->here : NEW, anywhere, 0);
}

/* Back or forward. */
static void go_to_visit(struct window *w, int i)
{
    struct web *web = w->data;
    const struct visit *v = &web->visits[i];
    if (!is_here(web, v->address)) {
        load(w, v->address, i, v->goal, 0);
        return;
    }
    web->visits[web->here].goal = reading_now(w);
    web->here = i;
    web->goal = v->goal;
    redraw(w);
}

static void cannot_follow(const char *link)
{
    char text[300];
    if (starts(link, "mailto:"))
        snprintf(text, sizeof(text), "This is an address for mail: %s\n"
                 "OctoOS can't send mail.", link + 7);
    else
        snprintf(text, sizeof(text), "Web can't show this: %s", link);
    ask(NOTE, text, "OK");
}

/* The address of a picture, as if it was a link: the way to save its file. It
 * is asked for as it was for this page. */
static void open_image(struct window *w, int image)
{
    const struct web *web = w->data;
    if (!join_address(whole, base_of(web), html_image(web->page, image)))
        return;
    int plain = web->images.encrypted && starts(whole, "http:");
    snprintf(written, sizeof(written), "%s%s", plain ? "https" : "",
             whole + (plain ? 4 : 0));
    go(w, written);
}

/* A folder, or a file in another window than this one. */
static void open_elsewhere(const char *address, void open(const char *path))
{
    static char file[PATH_SIZE];        /* on_disk changes if there is a
                                         * dialog */
    path_of(file, address);
    for (size_t n = strlen(file); n > 1 && file[n - 1] == '/'; )
        file[--n] = '\0';
    if (folder_exists(file) != 1)
        open(file);
    else if (open_directory)
        open_directory(file);
}

static void follow_link(struct window *w, const char *link)
{
    const struct web *web = w->data;
    /* One with only a # stays in this page, whatever its base is. */
    if (!join_address(whole, *link == '#' ? address_shown(web) : base_of(web),
                      link))
        cannot_follow(link);
    else if (open_directory && *whole == '/' && path_of(on_disk, whole) &&
             folder_exists(on_disk) == 1)
        open_elsewhere(whole, 0);       /* and this page stays */
    else
        go(w, whole);
}

/* The only button on that page. */
static void clear_history(struct window *w)
{
    const struct web *web = w->data;
    unsigned arrived = web->arrived;
    if (ask(CAUTION, "All pages in this list will be forgotten.",
            "Cancel|Clear") != 1)
        return;
    forget_pages();
    if (web->arrived == arrived)
        load(w, HISTORY, web->here, anywhere, 0);
}

/* A button of a form was pressed, or Enter in one of its fields. */
static void send_form(struct window *w, int control)
{
    struct web *web = w->data;
    if (web->what == NO_PAGE) {
        load(w, address_shown(web), web->here, anywhere, 1);
        return;
    }
    if (web->what != PAGE) {
        open_elsewhere(web->what == SAVED ? SAVED_IN : address_shown(web),
                       open_picture);
        return;
    }
    if (is_history(address_shown(web))) {
        clear_history(w);
        return;
    }
    if (html_control(web->page, control)->form < 0)
        return;                 /* only a script would know what it is for */
    stop_typing(w);
    int ready = html_query(web->page, control, written);
    if (ready > 0)
        follow_link(w, written);
    else
        ask(NOTE, ready ? "This form can't be sent. Web only knows forms that "
                          "look for something."
                        : "This is too long to be sent.", "OK");
}

static int can_press(const struct web *web, int button)
{
    return button == BACK ? web->here > 0 :
           button == FORWARD ? web->here + 1 < web->count :
           button == HOME || address_now(web)[0];
}

static void press_button(struct window *w, int button)
{
    struct web *web = w->data;
    switch (button) {
    case BACK:
        go_to_visit(w, web->here - 1);
        break;
    case FORWARD:
        go_to_visit(w, web->here + 1);
        break;
    case HOME:
        go(w, START);
        break;
    case RELOAD:
        if (web->next.address)
            stop(w);
        else if (is_busy(web))
            images_pause(&web->images, 1);
        else
            load(w, address_now(web), web->here, reading_now(w), 0);
        redraw(w);
        break;
    }
}

/* ---- drawing ------------------------------------------------------------ */

static void draw(struct window *w)
{
    struct web *web = w->data;
    struct marks m = {
        min(web->from, web->to), max(web->from, web->to), web->held,
        web->typing, 0
    };
    if (web->goal.place >= 0)
        return;
    if (web->page)
        html_draw(web->page, w->scroll, w->scroll + w->h, &m);
    else if (web->here >= 0 && !web->next.address)
        draw_paragraph(SMALL, 10, 8, w->w - 20, "There isn't enough memory to "
                       "show this page.", 0);
    if (web->typing >= 0 && has_field(web))
        field_draw(w, field_now(w));
}

/* ---- on paper ----------------------------------------------------------- */

/* The page that is drawn, for at_link. */
static const struct web *on_sheet;

static void at_link(int i, const struct rect *r)
{
    const char *link = html_link(on_sheet->page, i);
    if (join_address(whole, *link == '#' ? address_shown(on_sheet)
                     : base_of(on_sheet), link) && whole[0] != '/')
        link_area(r, whole);
}

static int draw_page(struct window *w, int page)
{
    static const struct marks m = { 0, 0, -1, -1, at_link };
    const struct rect all = { 0, 0, sheet_width(w), sheet_height(w) };
    struct web *web = w->data;
    int top, end = sheet_end(w, &top);
    (void)page;
    if (top < 0)
        return 0;
    on_sheet = web;
    draw_on((all.w - w->w) / 2, OVER - top, &all);
    html_draw(web->page, top, end, &m);
    web->printed = end;
    return 1;
}

static int printed(struct window *w)
{
    const struct web *web = w->data;
    return web->printed / (html_height(web->page) / 1000 + 1);
}

/* Neither another page comes now nor other lines, except in page_waits. What is
 * being typed is a part of the page. */
static void hold_page(struct window *w, int on)
{
    struct web *web = w->data;
    web->wait = images_stay = on;
    web->paper = on ? EACH_PICTURE : NO_PAPER;
    if (on && web->typing >= 0 && has_field(web))
        html_type(web->page, web->typing, web->field.text);
    if (!on && web->next.address)       /* this is more important again */
        images_pause(&web->images, 0);
}

/* All pictures have to be read before all lines are right. But perhaps there is
 * no room for all of them at the same time: then they come again, each for its
 * sheet. */
static int page_waits(struct window *w, int page)
{
    struct web *web = w->data;
    web->paper = page == ALL_PAGES ? EACH_PICTURE : NEXT_SHEET;
    if (page != ALL_PAGES)
        return bring_pictures(w) != FOREVER;
    web->printed = 0;
    unsigned lines = go_on(w);
    /* There is no page any more if it hasn't even memory for its lines. */
    if (!web->page || (bring_pictures(w) == FOREVER && lines == FOREVER))
        return 0;
    return 1 + images_unread(&web->images);
}

static int print(struct window *w, struct printing *p)
{
    const struct web *web = w->data;
    const char *address = address_shown(web);
    if (!web->page || web->what != PAGE)
        return 0;
    page_title(web, written);
    int kind = kind_by_name(written);
    if (!*html_title(web->page) && kind && kind != OTHER_FILE)
        written[ending_of(written) - written] = '\0';  /* not ".com" */
    on_disk[0] = '\0';
    if (address[0] == '/')
        path_of(on_disk, address);
    *p = (struct printing){
        .what = web->source == SOURCE_PICTURE ? "picture" : "page",
        .name = written, .draw = draw_page, .width = sheet_width(w),
        .height = sheet_height(w), .path = on_disk,
        .done = printed, .hold = hold_page, .waits = page_waits,
    };
    return 1;
}

/* ---- drawing the header ------------------------------------------------- */

/* One that has nothing to do has only every other dot. GREY could take whole
 * diagonal lines away, depending on where the window is. */
static void draw_button_of(const struct web *web, int i)
{
    static const int signs[BUTTONS] = {
        BACK_SIGN, FORWARD_SIGN, HOME_SIGN, RELOAD_SIGN
    };
    const struct picture *p = &art[i == RELOAD && is_busy(web)
                                   ? STOP_SIGN : signs[i]];
    int x = i * BUTTON_W + (BUTTON_W - 1 - p->w) / 2;
    int y = (HEADER - 1 - p->h) / 2;
    unsigned all = can_press(web, i) ? 0xFFFFFFFF : 0;
    for (int row = 0; row < p->h; row++)
        draw_row(x, y + row, p->bits[row] &
                 (all | (row & 1 ? 0xAAAAAAAA : 0x55555555)), BLACK);
    fill((i + 1) * BUTTON_W - 1, 0, 1, HEADER, BLACK);
}

/* How much of the next page is there. */
static void how_much(const struct web *web, char *text, int size)
{
    char got[24], all[24];
    show_size(got, web->next.told);
    show_size(all, web->next.size);
    if (!web->next.told)
        snprintf(text, (size_t)size, "Waiting…");
    else if (web->next.told < web->next.size)
        snprintf(text, (size_t)size, "%s of %s", got, all);
    else
        snprintf(text, (size_t)size, "%s", got);
}

/* If an address is too long, some of it is left out. But never the end of the
 * site's name, since everybody can have one that begins like another. */
static void draw_address(int x, int y, int width, const char *s)
{
    if ((starts(s, "http:") || starts(s, "https:")) &&
        text_width(SMALL, s) - 1 > width) {
        const char *site = site_in(s), *path = site + length_until(site, "/");
        path += *path == '/';
        int dots = text_width(SMALL, "…");
        int most = width + 1 - min(dots, text_width(SMALL, path));
        int all = bytes_width(SMALL, s, (int)(path - s)), cut = all > most;
        if (cut) {                      /* all of it, or nearly, is the name */
            x = draw_text(SMALL, x, y, "…", BLACK);
            most -= dots;
            all -= bytes_width(SMALL, s, (int)(site - s));
            s = site;
        }
        while (all > most && s < path) {
            uint32_t c;
            int n = max(utf8_get(s, (unsigned)(path - s), &c), 1);
            all -= bytes_width(SMALL, s, n);
            s += n;
        }
        x = draw_bytes(SMALL, x, y, s, (int)(path - s), BLACK);
        width = cut ? dots - 1 : width - all;
        s = path;
    }
    draw_text_in(SMALL, x, y, width, s, BLACK, LEFT);
}

/* An arrow stands before the address where a link leads to, or of a page that
 * is still coming. Without one it is always that of the page below: or somebody
 * could have his page under the name of a site that hasn't answered yet. */
static void draw_header(struct window *w, int width)
{
    const struct web *web = w->data;
    struct rect r = address_place(w);
    int y = r.y + (r.h - SMALL_HEIGHT) / 2;
    for (int i = 0; i < BUTTONS; i++)
        draw_button_of(web, i);
    fill(0, HEADER - 1, width, 1, BLACK);
    if (web->typing == ADDRESS) {
        field_draw(w, field_now(w));
        return;
    }
    if (web->next.address && web->next.late) {
        char came[60];
        how_much(web, came, sizeof(came));
        draw_text_in(SMALL, r.x, y, r.w, came, BLACK, RIGHT);
        r.w -= text_width(SMALL, came) + 8;
    }
    const char *text = address_now(web);
    /* The same one again can come so soon that it would only flicker. */
    int leads = web->next.address && (web->next.late ||
                strcmp(web->next.address, address_shown(web)) != 0);
    if (web->page && web->over.link >= 0) {
        const char *link = html_link(web->page, web->over.link);
        text = join_address(whole, *link == '#' ? address_shown(web)
                                                : base_of(web), link)
               ? whole : link;
        leads = 1;
    }
    if (leads) {
        r.x = draw_text(SMALL, r.x + 1, y, "→ ", BLACK) - 1;
        r.w -= text_width(SMALL, "→ ");
    } else if (is_safe(web)) {
        const struct picture *lock = &art[LOCK_SIGN];
        draw_picture(lock, r.x + 1, y + 2, 0);
        r.x += lock->w + 4;
        r.w -= lock->w + 4;
    }
    draw_address(r.x + 1, y, r.w - 1, text);
}

/* ---- the mouse ---------------------------------------------------------- */

/* Draw the lines between two places, as far as they are there already. */
static void redraw_between(struct window *w, int a, int b)
{
    const struct web *web = w->data;
    int top = html_top_of(web->page, min(a, b));
    int last = html_end_of(web->page, max(a, b));
    int bottom = last < 0 ? w->scroll + w->h : last;
    if (a != b && top >= 0)
        redraw_part(w, 0, top, w->w, bottom - top);
}

static void select(struct window *w, int from, int to)
{
    struct web *web = w->data;
    redraw_between(w, web->from, from);
    redraw_between(w, web->to, to);
    web->from = from;
    web->to = to;
}

/* From a letter to a letter. Another page may arrive meanwhile. */
static void select_text(struct window *w, int x, int y, int clicks, int mods)
{
    struct web *web = w->data;
    int place = html_look(web->page, x, y).place, from, to, held = 1;
    unsigned arrived = web->arrived;
    /* A window may go on below the screen, but the mouse doesn't. */
    int start = y - w->scroll, lowest = SCREEN_H - 1 - w->y;
    if (clicks == 2) {
        html_word(web->page, place, &from, &to);
        select(w, from, to);
        return;
    }
    select(w, mods & MOD_SHIFT ? web->from : place, place);
    while (held) {
        held = mouse_held(w, &x, &y);
        if (web->arrived != arrived || web->goal.place >= 0)
            return;
        if (y < w->scroll)
            scroll_to(w, w->scroll - min(w->scroll - y, LINE));
        else if (y >= w->scroll + w->h)
            scroll_to(w, w->scroll + min(y - w->scroll - w->h + 1, LINE));
        else if (y - w->scroll == lowest && start != lowest)
            scroll_to(w, w->scroll + LINE);
        select(w, web->from, html_look(web->page, x, y).place);
    }
}

/* It is inverted while the mouse is on it, and followed if the button is let go
 * there. */
static void press_link(struct window *w, int link)
{
    struct web *web = w->data;
    unsigned arrived = web->arrived;
    int x, y, down, on = 1;
    do {
        if (on != (web->held == link))
            redraw(w);
        web->held = on ? link : -1;
        down = mouse_held(w, &x, &y);
        if (web->arrived != arrived)
            return;
        on = x >= 0 && x < w->w && y >= w->scroll && y < w->scroll + w->h &&
             html_look(web->page, x, y).link == link;
    } while (down);
    web->held = -1;
    redraw(w);
    if (!on)
        return;
    follow_link(w, html_link(web->page, link));
}

/* For choose_from. */
struct picking {
    struct window *w;
    int control;
};

static void get_item(void *data, int i, struct choice *c)
{
    const struct picking *p = data;
    const struct web *web = p->w->data;
    int state;
    c->name = html_item(web->page, p->control, i, &state);
    c->on = state & ITEM_ON;
    c->grey = state & ITEM_GREY;
    c->is_title = state & ITEM_TITLE;
}

static void choose_item(void *data, int i)
{
    const struct picking *p = data;
    const struct web *web = p->w->data;
    html_pick(web->page, p->control, i);
    redraw(p->w);
}

/* A list to choose from opens over the page. */
static void open_list(struct window *w, int control)
{
    struct web *web = w->data;
    const struct control *k = html_control(web->page, control);
    struct rect r = html_rect(web->page, control);
    struct picking picking = { w, control };
    struct choices c = { .count = k->items, .now = -1, .many = k->many,
                         .get = get_item, .choose = choose_item,
                         .data = &picking };
    if (k->grey)
        return;
    for (int i = k->items - 1, state; i >= 0; i--) {
        html_item(web->page, control, i, &state);
        c.now = state & ITEM_ON ? i : c.now;
    }
    r.x += w->x;
    r.y += w->y - w->scroll;
    web->wait = 1;                      /* the page has to stay for that */
    choose_from(&c, &r);
    web->wait = 0;
}

static void use_control(struct window *w, int i, int x, int clicks, int mods)
{
    struct web *web = w->data;
    unsigned arrived = web->arrived;
    const struct control *c = html_control(web->page, i);
    struct rect r = html_rect(web->page, i);
    switch (c->kind) {
    case FIELD:
        if (web->typing != i)
            start_typing(w, i);
        field_click(w, field_now(w), x, clicks, mods);
        break;
    case BUTTON:
        if (press(w, &r, 6) && web->arrived == arrived)
            send_form(w, i);
        break;
    case BOX:
    case CHOICE:
        html_tick(web->page, i);
        redraw(w);
        break;
    case PICK:
        open_list(w, i);
        break;
    default:
        break;
    }
}

static void click(struct window *w, int x, int y, int clicks, int mods)
{
    struct web *web = w->data;
    if (!web->page || web->goal.place >= 0)
        return;
    struct spot s = html_look(web->page, x, y);
    if (web->typing != NOWHERE && web->typing != s.control)
        stop_typing(w);
    if (s.control >= 0)
        use_control(w, s.control, x, clicks, mods);
    else if (s.link >= 0 && !(mods & MOD_SHIFT))
        press_link(w, s.link);
    else if (s.image >= 0 && clicks == 2 && web->source != SOURCE_PICTURE)
        open_image(w, s.image);
    else
        select_text(w, x, y, clicks, mods);
}

/* The first click into the address selects all of it: mostly somebody wants
 * another one. */
static void click_header(struct window *w, int x, int y, int clicks, int mods)
{
    struct web *web = w->data;
    int i = x / BUTTON_W;
    (void)y;
    if (i < BUTTONS) {
        struct rect r = button_place(i);
        if (can_press(web, i) && press_header(w, &r) && can_press(web, i))
            press_button(w, i);
    } else if (web->typing != ADDRESS) {
        start_typing(w, ADDRESS);
    } else {
        field_click(w, field_now(w), x, clicks, mods);
    }
}

/* This is for the header. */
static void look_below_mouse(struct window *w)
{
    struct web *web = w->data;
    int x, y, link = web->over.link;
    mouse_in(w, &x, &y);
    if (w != active || menu_is_open || !web->page || web->goal.place >= 0 ||
        x < 0 || x >= w->w || y < w->scroll || y >= w->scroll + w->h)
        x = -1;
    if (x == web->x && y == web->y)
        return;
    web->x = x;
    web->y = y;
    web->over = (struct spot){ 0, -1, -1, -1 };
    if (x >= 0)
        web->over = html_look(web->page, x, y);
    if (web->over.link != link && web->typing != ADDRESS)
        redraw_address(w);
}

static int pointer(struct window *w, int x, int y)
{
    const struct web *web = w->data;
    if (!web->page || web->goal.place >= 0)
        return ARROW;
    struct spot s = html_look(web->page, x, y);
    const struct control *c = html_control(web->page, s.control);
    return s.link >= 0 ? FINGER : c && c->kind == FIELD ? BEAM : ARROW;
}

static int pointer_header(struct window *w, int x, int y)
{
    struct rect r = address_place(w);
    return inside(&r, x, y) ? BEAM : ARROW;
}

/* ---- keys and commands -------------------------------------------------- */

/* From the page to its fields, then to the address, and back to the page. */
static void next_field(struct window *w)
{
    const struct web *web = w->data;
    int i = web->typing == NOWHERE ? 0 : web->typing + 1;
    const struct control *c = 0;
    if (web->typing == ADDRESS) {
        stop_typing(w);
        return;
    }
    while (web->page && (c = html_control(web->page, i)) &&
           ((c->kind != FIELD && c->kind != PICK) || c->grey ||
            !html_rect(web->page, i).w))        /* or it has no place yet */
        i++;
    start_typing(w, c ? i : ADDRESS);
    if (c) {
        struct rect r = html_rect(web->page, i);
        scroll_into_view(w, r.y - 8, r.h + 16);
    }
}

static void enter(struct window *w)
{
    struct web *web = w->data;
    if (web->typing == ADDRESS) {
        int ready = typed_address(written, web->field.text);
        stop_typing(w);
        /* The same one again is to be loaded, even if it leads to a place in
         * its page: that may only say what was wrong. */
        if (ready && strcmp(written, address_shown(web)) == 0)
            load(w, written, web->here, anywhere, 0);
        else if (ready)
            go(w, written);
    } else if (web->typing >= 0) {
        send_form(w, web->typing);
    }
}

static void key(struct window *w, int key, const struct event *e)
{
    struct web *web = w->data;
    int page = w->h - LINE;
    if (key == '\t') {
        next_field(w);
        return;
    }
    if (key == 27) {
        if (is_busy(web))
            press_button(w, RELOAD);
        else
            stop_typing(w);
        return;
    }
    if (key == '\n') {
        enter(w);
        return;
    }
    if (has_field(web) && field_key(field_now(w), key, e)) {
        redraw_field(w);
        return;
    }
    if (web->typing >= 0 && (key == ' ' || key == KEY_UP || key == KEY_DOWN)) {
        open_list(w, web->typing);
        return;
    }
    switch (key) {
    case KEY_UP:
        scroll_to(w, w->scroll - LINE);
        break;
    case KEY_DOWN:
        scroll_to(w, w->scroll + LINE);
        break;
    case ' ':
        page = e->mods & MOD_SHIFT ? -page : page;
        /* fall through */
    case KEY_PAGE_DOWN:
        scroll_to(w, w->scroll + page);
        break;
    case KEY_PAGE_UP:
        scroll_to(w, w->scroll - page);
        break;
    case KEY_HOME:
        scroll_to(w, 0);
        break;
    case KEY_END:
        scroll_to(w, w->total);
        break;
    case '\b':
        if (can_press(web, BACK))
            press_button(w, BACK);
        break;
    }
}

/* A picture alone goes to the clipboard as it is, for Paint; among words it is
 * the text that describes it. What has neither leaves there what was there. */
static void copy(const struct web *web)
{
    int from = min(web->from, web->to), to = max(web->from, web->to);
    const struct bitmap *dots = html_picture(web->page, from, to);
    struct bitmap b;
    if (dots) {
        if (!new_bitmap(&b, dots->w, dots->h)) {
            complain("There isn't enough memory for the clipboard.");
            return;
        }
        memcpy(b.words, dots->words, (size_t)(b.h * WORDS(b.w)) * 4);
        clip_picture(&b);
        return;
    }
    if (to - from > LONG)
        busy();
    int n = html_copy(web->page, from, to, 0);
    if (!n)
        return;
    char *text = malloc((size_t)n + 1);
    if (!text) {
        complain("There isn't enough memory for the clipboard.");
        return;
    }
    html_copy(web->page, from, to, text);
    set_clipboard(text, n);
    free(text);
}

/* ---- finding a word ----------------------------------------------------- */

/* Behind what is selected, or else from the top of the window on, but not in a
 * line of which hardly anything is left there. If not all of the word can be
 * seen now, it comes into the middle. There, or where it was, it also stays
 * when pictures come. */
static int find(struct window *w, const char *word)
{
    struct web *web = w->data;
    int first = min(web->from, web->to), last = max(web->from, web->to), to;
    if (!web->page)
        return NOT_FOUND;
    int from = first != last ? last
                             : html_place(web->page, w->scroll + LINE / 4);
    if (html_last(web->page) > LONG)
        busy();
    if (!html_find(web->page, word, &from, &to)) {
        from = 0;
        if (!html_find(web->page, word, &from, &to))
            return NOT_FOUND;
    }
    stop_typing(w);
    select(w, from, to);
    int top = html_top_of(web->page, from);
    int bottom = html_end_of(web->page, to - 1);
    int is_seen = web->goal.place < 0 && top >= w->scroll &&
                  bottom >= 0 && bottom <= w->scroll + w->h;
    web->goal = (struct goal){
        from, is_seen ? w->scroll - top : LINE / 2 - w->h / 2, 0
    };
    to_goal(w);                         /* now, or when it has its lines */
    if (from != first || to != last)
        return FOUND;
    if (web->goal.place < 0)
        keep_in_sight = (struct rect){ w->x, w->y + top - w->scroll, w->w,
                                       bottom - top };
    return FOUND_SAME;
}

/* ---- the menu Go -------------------------------------------------------- */

enum {
    /* BACK, FORWARD and HOME come first, and then a line. */
    GO_HISTORY = 4, GO_KEPT = 6
};
_Static_assert(GO_KEPT + LINKS_MOST <= DO_WINDOW - DO_OWN, "too many rows");

static int menu(struct window *w, int row, struct own_item *item)
{
    static const struct own_item items[GO_KEPT] = {
        { "Back", 0 }, { "Forward", 0 }, { "Start Page", 0 }, { 0, 0 },
        { "History", 0 }, { 0, 0 },
    };
    int kept = kept_pages();
    const char *address;
    (void)w;
    if (row < GO_KEPT)
        *item = items[row];
    else if (row < GO_KEPT + kept)
        *item = (struct own_item){ kept_page(row - GO_KEPT, &address), 0 };
    return kept ? GO_KEPT + kept : GO_HISTORY + 1;
}

static void menu_opens(struct window *w)
{
    (void)w;
    look_at_kept();
}

static void use_menu(struct window *w, int row)
{
    const char *address;
    if (row < GO_HISTORY) {
        press_button(w, row);
    } else if (row == GO_HISTORY) {
        go(w, HISTORY);
    } else {
        kept_page(row - GO_KEPT, &address);
        if (join_address(whole, START, address))
            go(w, whole);
        else
            cannot_follow(address);
    }
}

/* ---- pages as files ----------------------------------------------------- */

static int not_so(struct window *w)
{
    (void)w;
    return 0;
}

static void saved(struct window *w, int is_saved)
{
    (void)w;
    (void)is_saved;
}

/* A page from the network gets a line that says from where, so that its links
 * go on leading there. If it has such a line itself, the first one counts. A
 * picture is saved as it came. */
static int write_source(struct window *w, int fd)
{
    const struct web *web = w->data;
    static const char before[] = "<base href=\"", after[] = "\">\n";
    const char *base = base_of(web), *part;
    int size, n;
    const char *source = html_source(web->page, &size);
    if (address_shown(web)[0] != '/' && web->source == SOURCE_HTML) {
        write(fd, before, sizeof(before) - 1);
        while ((part = next_escaped(&base, &n)))
            write(fd, part, n);
        write(fd, after, sizeof(after) - 1);
    }
    return write(fd, source, size) == size;
}

/* What is missing in the name of a file for this page. */
static const char *ending_for(const struct web *web, const char *name)
{
    int size;
    const char *source = html_source(web->page, &size);
    if (web->source == SOURCE_HTML)
        return kind_by_name(name) == WEB_FILE ? "" : ".html";
    if (*ending_of(name))
        return "";
    if (web->source == SOURCE_TEXT)
        return ".txt";
    switch (picture_kind(source, size)) {
    case PICTURE_GIF:   return ".gif";
    case PICTURE_PNG:   return ".png";
    case PICTURE_JPEG:  return ".jpg";
    default:            return ".bmp";
    }
}

/* It is only a paper for as long as that takes: what somebody does to the file
 * later is of no concern here. */
static void save_as(struct window *w)
{
    static const struct paper_kind kind = {
        .what = "page", .ending = ".html", .is_changed = not_so,
        .is_empty = not_so, .set_saved = saved, .write = write_source,
    };
    static struct paper p;
    static char path[PATH_SIZE];
    struct web *web = w->data;
    char title[NAME_SIZE], text[80];
    const char *address = address_shown(web);
    path[0] = '\0';
    if (address[0] == '/' && !is_history(address))      /* it is no page */
        path_of(path, address);
    paper_init(&p, &kind, path, "");
    p.w = w;
    if (web->source == SOURCE_PICTURE)
        p.what = "picture";
    if (!*path) {
        name_in(title, address);
        snprintf(p.name, sizeof(p.name), "%s%s", title,
                 ending_for(web, title));
    }
    snprintf(text, sizeof(text), "Only the beginning of this %s is here. Save "
             "that?", p.what);
    web->wait = 1;                      /* the page has to stay for that */
    if (html_is_whole(web->page) ||
        ask(CAUTION, text, "Cancel|Save") == 1)
        paper_save_as(&p);
    web->wait = 0;
    show_title(w);
}

/* ---- commands ----------------------------------------------------------- */

/* The others can't be read there. */
static int is_for_paint(const struct web *web)
{
    int size;
    const char *source = html_source(web->page, &size);
    return picture_kind(source, size) == PICTURE_BMP;
}

/* Is anything to be copied in what is selected? In a long piece there mostly
 * is, and it would take time to look. */
static int can_copy(const struct web *web)
{
    int from = min(web->from, web->to), to = max(web->from, web->to);
    return to - from > LONG || html_picture(web->page, from, to) ||
           html_copy(web->page, from, to, 0) > 0;
}

static int can(struct window *w, int command)
{
    const struct web *web = w->data;
    int is_page = web->page && web->what == PAGE;
    if (command >= DO_OWN && command < DO_WINDOW)
        return command >= DO_OWN + GO_HISTORY ||
               can_press(web, command - DO_OWN);
    switch (command) {
    case DO_NEW:        return 1;
    case DO_SAVE:       return is_page && !same_page(address_shown(web), START);
    case DO_SAVE_AS:    return is_page;
    case DO_RUN:        return is_page && address_shown(web)[0] == '/' &&
                               (web->source != SOURCE_PICTURE ||
                                is_for_paint(web));
    }
    if (has_field(web))
        return field_can(&web->field, command);
    return web->page && ((command == DO_COPY && can_copy(web)) ||
                         command == DO_SELECT_ALL);
}

static void command(struct window *w, int command)
{
    struct web *web = w->data;
    char title[NAME_SIZE];
    if (command >= DO_OWN && command < DO_WINDOW) {
        use_menu(w, command - DO_OWN);
        return;
    }
    switch (command) {
    case DO_NEW:
        open_web();
        return;
    case DO_SAVE:
        page_title(web, title);
        web->wait = 1;                  /* its address has to stay */
        keep_page(title, address_shown(web));
        web->wait = 0;
        return;
    case DO_SAVE_AS:
        save_as(w);
        return;
    case DO_RUN:
        open_elsewhere(address_shown(web), web->source == SOURCE_PICTURE
                       ? open_picture : open_document);
        return;
    }
    if (has_field(web)) {
        field_command(field_now(w), command);
        redraw_field(w);
    } else if (command == DO_COPY) {
        copy(web);
    } else if (command == DO_SELECT_ALL) {
        select(w, 0, html_last(web->page));
    }
}

/* ---- the window --------------------------------------------------------- */

static unsigned run(struct window *w)
{
    struct web *web = w->data;
    look_below_mouse(w);
    if (web->wait)                      /* but pictures don't change its lines,
                                         * and others want to read theirs */
        return bring_pictures(w);
    unsigned next = web->next.address ? come(w) : FOREVER;
    unsigned lines = go_on(w), pictures = FOREVER;
    /* While all lines are made again because of some pictures, others come: so
     * that isn't done for each of them. */
    if (lines || (web->page && html_has_old(web->page)))
        pictures = bring_pictures(w);
    lines = lines < pictures ? lines : pictures;
    return lines < next ? lines : next;
}

static void tick(struct window *w)
{
    struct web *web = w->data;
    if (w == active && has_field(web))
        redraw_field(w);
    if (web->next.address && ticks() - web->next.since > NOT_SOON) {
        web->next.late = 1;
        web->next.told = web->next.got;
        redraw_address(w);
    }
}

/* The same text stays at the top. */
static void resized(struct window *w)
{
    struct web *web = w->data;
    unsigned start = ticks();
    if (web->next.page)
        html_width(web->next.page, w->w);
    if (!web->page)
        return;
    web->goal = goal_now(w);
    html_width(web->page, w->w);
    web->all = 0;
    web->x = LOOK_AGAIN;
    while (web->goal.place >= 0 && ticks() - start < SOON &&
           go_on(w) != FOREVER)
        ;
}

static void close_web(struct window *w)
{
    struct web *web = w->data;
    stop_reading(web);
    html_free(web->next.page);
    drop_page(web);
    free(web->next.address);
    for (int i = 0; i < web->count; i++)
        free(web->visits[i].address);
    free(web);
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 220, .min_h = 80, .line = LINE,
    .header = HEADER, .draw = draw, .draw_header = draw_header,
    .click = click, .click_header = click_header, .key = key, .tick = tick,
    .run = run, .resized = resized, .may_close = may_stop,
    .close = close_web, .can = can, .command = command, .pointer = pointer,
    .pointer_header = pointer_header, .menu_name = "Go", .menu = menu,
    .menu_opens = menu_opens, .find = find, .print = print,
};

static void open_address(const char *address)
{
    struct web *web = malloc(sizeof(*web));
    if (!web) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(web, 0, sizeof(*web));
    web->here = web->next.fd = web->next.out = web->held = web->x = -1;
    web->goal.place = web->over.link = web->over.control = -1;
    web->typing = NOWHERE;
    struct window *w = open_window(&kind, "Web", WIDTH, HEIGHT, web);
    if (!w) {
        free(web);
        return;
    }
    w->new_item = "New Web Window";
    w->save_item = "Keep This Page";
    w->run_item = "Edit";
    load(w, address, NEW, anywhere, 0);
}

void open_web(void)
{
    open_address(START);
}

/* This leads to a file that has another path now. */
static void follow_file(char **address, const char *from, const char *to)
{
    const char *old = *address;
    if (!old || *old != '/' || !path_of(on_disk, old) ||
        !follow(on_disk, from, to))
        return;
    address_of(written, on_disk);
    snprintf(whole, sizeof(whole), "%s%s", written,
             old + length_until(old, "?#"));
    char *new = copy_of(whole);
    if (!new)
        return;
    free(*address);
    *address = new;
}

void pages_follow(const char *from, const char *to)
{
    for (struct window *w = windows; w; w = w->below) {
        struct web *web = w->data;
        if (w->kind != &kind)
            continue;
        for (int i = 0; i < web->count; i++)
            follow_file(&web->visits[i].address, from, to);
        follow_file(&web->next.address, from, to);
        if (web->here >= 0)
            show_title(w);              /* it can be the name of the file */
        redraw(w);
    }
}

void open_page(const char *path)
{
    struct window *w = windows;
    address_of(written, path);
    while (w && (w->kind != &kind || !same_page(written, address_now(w->data))))
        w = w->below;
    if (!w) {
        open_address(written);
        return;
    }
    activate(w);
    const struct web *web = w->data;
    if (web->next.address)              /* it is coming already */
        load(w, written, web->next.visit, web->next.goal, 0);
    else
        load(w, written, web->here, reading_now(w), 0);
}
