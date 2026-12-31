#include "desktop.h"
#include "disk.h"
#include "html.h"

/*
 * Web: simple pages in a window. What is in a page, and where, html.c knows.
 * Here are the window, the files that pages come from, and the way back.
 *
 * A page comes in pieces, in `run`, while everything else goes on. The one that
 * is shown stays until there is enough of the new one to fill the window. If
 * something is wrong, a page says so, and it has the address that was asked
 * for.
 */

#define START    "/web/start.html"
#define WIDTH    400            /* of a new window */
#define HEIGHT   240
#define HEADER   23             /* with the line below it */
#define BUTTON_W 23             /* with the line beside it */
#define BAR      16             /* the header is so much wider than the page */
#define LINE     26             /* an arrow scrolls so far */
#define TALLEST  24             /* no line in a page is higher */
#define VISITS   30
#define PIECE    4096           /* bytes that are read at a time */
#define LONG     65536          /* bytes: this may take a moment */
#define SOON     5              /* ticks that nobody notices */
#define NOT_SOON 30

enum { BACK, FORWARD, HOME, RELOAD, BUTTONS };

/* What belongs to the top of the window: a place in the page, or -1, and how
 * far below the top of its line. */
struct goal {
    int place, below;
};

struct visit {
    char *address;
    struct goal goal;           /* where it was when somebody left it */
};

struct web {
    struct page *page;          /* null if there is no memory for any */
    struct visit visits[VISITS];
    int count, here;            /* here is -1 before the first one */
    struct goal goal;           /* to scroll there as soon as there are enough
                                 * lines. Until then, nothing is drawn */
    int all;                    /* the page has all its lines */
    unsigned told;              /* when w->total was said to be so high */

    /* What comes. */
    struct {
        char *address;          /* null: nothing */
        struct page *page;
        int visit;              /* its number, or NEW */
        struct goal goal;       /* -1: where its address leads to */
        int fd;                 /* or -1: all of it has been read */
        int got, told;          /* bytes; and what the header says */
        unsigned since;
        int is_problem;         /* it only says what is wrong */
    } next;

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

/* For a moment: they would be too much for the stack. What is drawn uses the
 * second one, so it is lost when a dialog opens. */
static char written[LINK_SIZE], whole[LINK_SIZE];

/* ---- addresses ---------------------------------------------------------- */

static char *copy_of(const char *s)
{
    size_t n = strlen(s) + 1;
    char *copy = malloc(n);
    if (copy)
        memcpy(copy, s, n);
    return copy;
}

/* Do both begin with this? Letters may be small or capital. */
static int starts(const char *s, const char *with)
{
    while (*with && lower(*s) == *with) {
        s++;
        with++;
    }
    return !*with;
}

/* The same page, perhaps at another place in it. */
static int same_page(const char *a, const char *b)
{
    while (*a && *a != '#' && *a == *b) {
        a++;
        b++;
    }
    return (!*a || *a == '#') && (!*b || *b == '#');
}

/* What is in front of the colon in "mailto:me": how long that is, or 0. */
static int scheme(const char *link)
{
    int n = 0;
    while ((lower(link[n]) >= 'a' && lower(link[n]) <= 'z') ||
           (n && link[n] && strchr("0123456789+-.", link[n])))
        n++;
    return link[n] == ':' ? n : 0;
}

/* Take "." and ".." out of the first n bytes. Returns how many are left. */
static int tidy_path(char *path, int n)
{
    int to = 0;
    for (int i = 0, end; i < n; i = end) {
        for (end = i + 1; end < n && path[end] != '/'; )
            end++;
        int length = end - i;           /* of "/name" */
        int up = length == 3 && path[i + 1] == '.' && path[i + 2] == '.';
        if (up || (length == 2 && path[i + 1] == '.')) {
            while (up && to > 0 && path[--to] != '/')
                ;
            if (end == n)               /* what is left is a folder */
                path[to++] = '/';
        } else {
            memmove(path + to, path + i, (size_t)length);
            to += length;
        }
    }
    if (!to)
        path[to++] = '/';
    return to;
}

static int length_until(const char *s, const char *marks)
{
    int n = 0;
    while (s[n] && !strchr(marks, s[n]))
        n++;
    return n;
}

/* What a link in a page means, as a whole address: "/web/page.html#end" on the
 * disk, or "http://...". Returns 0 if it leads to something else, or is too
 * long. In a page from the network, a / isn't that of the disk. */
static int join_address(char to[LINK_SIZE], const char *base, const char *link)
{
    int n = 0, size = (int)strlen(link);
    if (scheme(link)) {
        if (!starts(link, "http:") && !starts(link, "https:"))
            return 0;
    } else if (link[0] == '/' && link[1] == '/') {
        memcpy(to, "http:", 5);         /* on another computer */
        n = 5;
    } else if (base[0] != '/') {
        return 0;
    } else if (link[0] != '/') {
        n = length_until(base, link[0] == '#' ? "#" : "?#");
        while (n > 0 && base[n - 1] != '/' && !strchr("?#", link[0]))
            n--;
        if (n + size >= LINK_SIZE)
            return 0;
        memcpy(to, base, (size_t)n);
    }
    if (n + size >= LINK_SIZE)
        return 0;
    memcpy(to + n, link, (size_t)size + 1);
    if (to[0] == '/') {
        int end = length_until(to, "?#"), left = tidy_path(to, end);
        memmove(to + left, to + end, strlen(to + end) + 1);
    }
    return 1;
}

static int hex_digit(char c)
{
    c = lower(c);
    return c >= '0' && c <= '9' ? c - '0' :
           c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

/* The file that an address is about: "/my%20page.html#end" is in "/my
 * page.html". 0 if that is too long. */
static int path_of(char path[PATH_SIZE], const char *address)
{
    int n = 0;
    path[0] = '\0';
    for (; *address && *address != '#' && *address != '?'; address++) {
        char c = *address;
        if (c == '%' && hex_digit(address[1]) >= 0 &&
            hex_digit(address[2]) >= 0) {
            c = (char)(hex_digit(address[1]) * 16 + hex_digit(address[2]));
            address += 2;
        }
        if (!c || n == PATH_SIZE - 1)
            return 0;
        path[n++] = c;
        path[n] = '\0';
    }
    return 1;
}

/* The other way round. */
static void address_of(char address[LINK_SIZE], const char *path)
{
    int n = 0;
    for (; *path && n < LINK_SIZE - 4; path++) {
        if (strchr("%#?", *path)) {
            snprintf(address + n, 4, "%%%x", (unsigned)*path);
            n += 3;
        } else {
            address[n++] = *path;
        }
    }
    address[n] = '\0';
}

/* What somebody has typed: "example.com" is "http://example.com/". */
static int typed_address(char to[LINK_SIZE], char *text)
{
    const char *s = trim(text);
    int n = scheme(s);
    if (strlen(s) + 9 >= LINK_SIZE)
        return 0;
    /* In "example.com:80" that isn't one. */
    int has_one = s[0] == '/' || (n && s[n + 1] == '/');
    snprintf(to, LINK_SIZE, "%s%s", has_one ? "" : "http://", s);
    const char *host = starts(to, "http://") ? to + 7 :
                       starts(to, "https://") ? to + 8 : 0;
    if (host && !strchr(host, '/'))
        snprintf(to + strlen(to), 2, "/");
    return *s != 0;
}

/* ---- typing ------------------------------------------------------------- */

static const char *address_shown(const struct web *web)
{
    return web->here >= 0 ? web->visits[web->here].address : "";
}

/* What comes has the address in the header already. */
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

/* The field, where it is now. */
static struct field *field_now(const struct window *w)
{
    struct web *web = w->data;
    if (web->typing >= 0) {
        struct rect r = html_control(web->page, web->typing)->r;
        web->field.r = (struct rect){ r.x + 3, r.y + 1, r.w - 6, r.h - 2 };
    } else {
        web->field.r = address_place(w);
    }
    return &web->field;
}

static void redraw_field(struct window *w)
{
    const struct web *web = w->data;
    const struct rect *r = &field_now(w)->r;
    if (web->typing == ADDRESS)
        redraw_header(w, r);
    else if (web->typing >= 0)
        redraw_part(w, r->x, r->y, r->w, r->h);
}

/* What has been typed in the page stays there. */
static void stop_typing(struct window *w)
{
    struct web *web = w->data;
    redraw_field(w);
    if (web->typing >= 0)
        html_type(web->page, web->typing, web->field.text);
    web->typing = NOWHERE;
}

/* In the address, or in a field of the page. */
static void start_typing(struct window *w, int where)
{
    struct web *web = w->data;
    stop_typing(w);
    web->typing = where;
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
    }
    return g;
}

/* Where an address leads to in its page. */
static struct goal goal_of(const struct page *p, const char *address)
{
    const char *name = strchr(address, '#');
    struct goal g = { name ? html_name(p, name + 1) : 0, -8 };
    g.place = max(g.place, 0);
    return g;
}

/* How far to scroll for it, or -1 as long as there aren't enough lines. */
static int height_of(const struct page *p, const struct goal *g, int h,
                     int all)
{
    int top = html_top_of(p, g->place);
    if (top < 0 || (!all && html_height(p) < top + g->below + h))
        return -1;
    return max(top + g->below, 0);
}

static void to_goal(struct window *w)
{
    struct web *web = w->data;
    int y = web->goal.place < 0 ? -1
            : height_of(web->page, &web->goal, w->h, web->all);
    if (y < 0)
        return;
    web->goal.place = -1;
    set_total(w, html_height(web->page));
    scroll_to(w, y);
    redraw(w);
}

/* ---- where a page comes from -------------------------------------------- */

static void stop_reading(struct web *web)
{
    if (web->next.fd >= 0)
        close(web->next.fd);
    web->next.fd = -1;
}

/* The page that is shown stays, and has its address again. */
static void stop(struct window *w)
{
    struct web *web = w->data;
    stop_reading(web);
    html_free(web->next.page);
    free(web->next.address);
    web->next.page = 0;
    web->next.address = 0;
    redraw(w);
}

static void add(struct page *p, const char *html)
{
    html_add(p, html, (int)strlen(html));
}

/* Text that may have anything in it. */
static void add_text(struct page *p, const char *text)
{
    for (; *text; text++) {
        if (strchr("<&\"", *text))
            add(p, *text == '<' ? "&lt;" : *text == '&' ? "&amp;" : "&quot;");
        else
            html_add(p, text, 1);
    }
}

/* In the place of what should have come, a page that says what is wrong with
 * what `about` names. Another address to try can be null. */
static void problem(struct window *w, const char *title, const char *about,
                    const char *text, const char *other)
{
    struct web *web = w->data;
    stop_reading(web);
    html_free(web->next.page);
    struct page *p = web->next.page = html_new(0);
    web->next.is_problem = 1;
    if (!p)
        return;
    html_width(p, w->w);
    add(p, "<title>");
    add_text(p, title);
    add(p, "</title><h1>");
    add_text(p, title);
    add(p, "</h1><p>“");
    add_text(p, about);
    add(p, "” ");
    add_text(p, text);
    if (other) {
        add(p, "<p>Perhaps this works: <a href=\"");
        add_text(p, other);
        add(p, "\">");
        add_text(p, other);
        add(p, "</a>");
    }
    html_end(p);
}

static void cannot_read(struct window *w)
{
    char text[300];
    snprintf(text, sizeof(text), "can't be read. %s", kernel_says());
    problem(w, "This page can't be read", address_now(w->data), text, 0);
}

static void open_file(struct window *w)
{
    static char path[PATH_SIZE], folder[PATH_SIZE];
    static struct dir_entry e;
    struct web *web = w->data;
    int known = path_of(path, web->next.address);
    if (known && folder_exists(path) == 1) {
        problem(w, "This is a folder", path, "is a folder, not a page.", 0);
        return;
    }
    folder_around(folder, path);
    known = known && folder_exists(folder) != 0;
    forget();
    int fd = web->next.fd = known ? open(path, O_TRY) : E_MISSING;
    if (fd == E_MISSING && same_path(path, START)) {
        problem(w, "There is no start page", START, "isn't there. All other "
                "pages can still be opened: click on the line above, type an "
                "address, and press Enter.", 0);
        return;
    }
    if (fd == E_MISSING) {
        problem(w, "There is no such page", web->next.address, "isn't on the "
                "disk. Is its name spelled right? It can be changed above.",
                0);
        return;
    }
    if (fd < 0) {
        cannot_read(w);
        return;
    }
    const char *ending = ending_of(path);
    int html = compare(ending, ".html") == 0 || compare(ending, ".htm") == 0;
    int kind = html ? TEXT_FILE : kind_by_look(path);
    if (kind != TEXT_FILE && kind != BASIC_FILE) {
        problem(w, "This isn't a page", name_of(path),
                "is neither a page nor a text.", 0);
        return;
    }
    web->next.page = html_new(!html);
    if (web->next.page) {
        html_width(web->next.page, w->w);
        if (look_up(path, &e))
            html_size(web->next.page, e.size);
    }
}

/* Some sites have the same pages for those who can't do that. */
static void open_without_https(struct window *w, const char *address)
{
    snprintf(whole, sizeof(whole), "http%s", address + 5);
    problem(w, "This page is encrypted", address, "begins with https. Such "
            "pages are encrypted on their way, and OctoOS can't read them.",
            whole);
}

static void open_next(struct window *w)
{
    struct web *web = w->data;
    const char *address = web->next.address;
    web->next.got = web->next.told = web->next.is_problem = 0;
    if (address[0] == '/')
        open_file(w);
    else if (starts(address, "https:"))
        open_without_https(w, address);
    else
        problem(w, "This page is on another computer", address, "can't be "
                "loaded: Web only shows pages that are on the disk.", 0);
}

/* There may be enough memory for the new page without the one that is
 * shown. */
static void open_again(struct window *w)
{
    struct web *web = w->data;
    web->visits[web->here].goal = goal_now(w);
    if (web->typing >= 0)
        web->typing = NOWHERE;
    html_free(web->page);
    html_free(web->next.page);
    web->page = web->next.page = 0;
    web->goal.place = web->held = web->over.link = -1;
    stop_reading(web);
    open_next(w);
    set_total(w, w->h);
    redraw(w);
}

/* Begin to load a page. */
static void load(struct window *w, const char *address, int visit,
                 struct goal goal)
{
    struct web *web = w->data;
    char *copy = copy_of(address);
    if (web->typing == ADDRESS)
        stop_typing(w);
    stop(w);
    if (!copy) {
        complain("There isn't enough memory for another page.");
        return;
    }
    web->next.address = copy;
    web->next.visit = visit;
    web->next.goal = goal;
    web->next.since = ticks();
    open_next(w);
    redraw(w);
}

/* The next bytes of what comes: 0 at its end, and less if they can't be
 * read. */
static int read_piece(struct web *web, char *bytes, int n)
{
    return read(web->next.fd, bytes, n);
}

/* After what is shown now, forget what somebody has been to before going
 * back. */
static void add_visit(struct web *web, char *address)
{
    while (web->count > web->here + 1)
        free(web->visits[--web->count].address);
    if (web->count == VISITS) {
        free(web->visits[0].address);
        memmove(web->visits, web->visits + 1,
                --web->count * sizeof(web->visits[0]));
    }
    web->here = web->count++;
    web->visits[web->here] = (struct visit){ address, { 0, -8 } };
}

/* There is enough of the new page to show it, or no memory for any. */
static void arrive(struct window *w, int all)
{
    struct web *web = w->data;
    if (web->page && web->next.visit != web->here)
        web->visits[web->here].goal = goal_now(w);
    if (web->typing >= 0)               /* that was in the old one */
        web->typing = NOWHERE;
    html_free(web->page);
    web->page = web->next.page;
    web->next.page = 0;
    if (web->next.visit == NEW) {
        add_visit(web, web->next.address);
    } else {
        web->here = web->next.visit;
        free(web->next.address);
    }
    web->next.address = 0;
    web->goal = web->next.goal;
    web->all = all;
    web->told = ticks();
    web->from = web->to = 0;
    web->held = web->over.link = web->over.control = -1;
    web->x = LOOK_AGAIN;
    web->arrived++;

    const char *title = web->page ? html_title(web->page) : "";
    set_title(w, *title ? title : name_of(address_now(web)));
    w->scroll = 0;
    if (web->page)
        to_goal(w);
    else
        web->goal.place = -1;
    redraw(w);
}

/* Some more of it. */
static void come(struct window *w)
{
    static char piece[PIECE];
    struct web *web = w->data;
    struct page *p = web->next.page;
    if (p && web->next.fd >= 0) {
        int n = read_piece(web, piece, PIECE);
        if (n < 0) {
            cannot_read(w);
            return;
        }
        html_add(p, piece, n);
        web->next.got += n;
        if (n == 0) {
            stop_reading(web);
            html_end(p);
        }
    }
    enum page_state state = p ? html_work(p) : HTML_FAILED;
    if (state == HTML_FAILED && !web->next.is_problem) {
        if (web->page)
            open_again(w);
        else
            problem(w, "This page is too large", address_now(web),
                    "needs more memory than there is.", 0);
        return;
    }
    if (state == HTML_FAILED) {
        stop_reading(web);
        html_free(p);
        web->next.page = 0;
    } else if (!html_height(p)) {       /* it hasn't been read yet */
        return;
    } else {
        if (web->next.goal.place < 0)
            web->next.goal = goal_of(p, web->next.address);
        if (state != HTML_READY &&
            height_of(p, &web->next.goal, w->h, 0) < 0)
            return;
    }
    arrive(w, state == HTML_READY);
}

/* A few more lines of the page that is shown. Returns 0 if it has all of
 * them. */
static int go_on(struct window *w)
{
    struct web *web = w->data;
    if (!web->page || (web->all && web->goal.place < 0))
        return 0;
    enum page_state state = web->all ? HTML_READY : html_work(web->page);
    if (state == HTML_FAILED) {
        /* For the new width: there isn't enough for as many lines. */
        web->typing = web->typing == ADDRESS ? ADDRESS : NOWHERE;
        html_free(web->page);
        web->page = 0;
        web->goal.place = -1;
        set_total(w, w->h);
        redraw(w);
        return 0;
    }
    web->all = state == HTML_READY;
    if (web->goal.place >= 0) {
        to_goal(w);
    } else if (web->all || ticks() - web->told > NOT_SOON) {
        web->told = ticks();            /* that draws all of it */
        set_total(w, html_height(web->page));
    }
    return 1;
}

/* ---- going somewhere ---------------------------------------------------- */

static const struct goal anywhere = { -1, 0 };

/* Is this only another place in the page that is shown? */
static int is_here(const struct web *web, const char *address)
{
    return web->page && !web->next.address &&
           same_page(address, address_shown(web));
}

static void go(struct window *w, const char *address)
{
    struct web *web = w->data;
    char *copy;
    if (is_here(web, address) && strchr(address, '#') &&
        (copy = copy_of(address))) {
        web->visits[web->here].goal = goal_now(w);
        add_visit(web, copy);
        web->goal = goal_of(web->page, copy);
        redraw(w);
        return;
    }
    int same = web->here >= 0 && strcmp(address, address_shown(web)) == 0;
    load(w, address, same ? web->here : NEW, anywhere);
}

/* Back or forward. */
static void go_to_visit(struct window *w, int i)
{
    struct web *web = w->data;
    const struct visit *v = &web->visits[i];
    if (!is_here(web, v->address)) {
        load(w, v->address, i, v->goal);
        return;
    }
    web->visits[web->here].goal = goal_now(w);
    web->here = i;
    web->goal = v->goal;
    redraw(w);
}

/* From a page with the address `from`. */
static void follow(struct window *w, const char *from, const char *link)
{
    char text[300];
    if (join_address(whole, from, link)) {
        go(w, whole);
        return;
    }
    if (starts(link, "mailto:"))
        snprintf(text, sizeof(text), "This is an address for mail: %s\n"
                 "OctoOS can't send mail.", link + 7);
    else
        snprintf(text, sizeof(text), "Web can't show this: %s", link);
    ask(NOTE, text, "OK");
}

/* A button of a form was pressed, or Enter in one of its fields. */
static void send_form(struct window *w, int control)
{
    struct web *web = w->data;
    stop_typing(w);
    int ready = html_query(web->page, control, written);
    if (ready > 0)
        follow(w, address_shown(web), written);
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
        else
            load(w, address_now(web), web->here, goal_now(w));
        break;
    }
}

/* ---- drawing ------------------------------------------------------------ */

static void draw(struct window *w)
{
    struct web *web = w->data;
    struct marks m = {
        min(web->from, web->to), max(web->from, web->to), web->held,
        web->typing
    };
    if (web->goal.place >= 0)
        return;
    if (web->page)
        html_draw(web->page, w->scroll, w->scroll + w->h, &m);
    else if (web->here >= 0 && !web->next.address)
        draw_paragraph(SMALL, 10, 8, w->w - 20, "There isn't enough memory to "
                       "show this page.", 0);
    if (web->typing >= 0)
        field_draw(w, field_now(w));
}

/* One that has nothing to do has only every other dot. GREY could take whole
 * diagonal lines away, depending on where the window is. */
static void draw_button_of(const struct web *web, int i)
{
    static const int signs[BUTTONS] = {
        BACK_SIGN, FORWARD_SIGN, HOME_SIGN, RELOAD_SIGN
    };
    const struct picture *p = &art[i == RELOAD && web->next.address
                                   ? STOP_SIGN : signs[i]];
    int x = i * BUTTON_W + (BUTTON_W - 1 - p->w) / 2;
    int y = (HEADER - 1 - p->h) / 2;
    unsigned all = can_press(web, i) ? 0xFFFFFFFF : 0;
    for (int row = 0; row < p->h; row++)
        draw_row(x, y + row, p->bits[row] &
                 (all | (row & 1 ? 0xAAAAAAAA : 0x55555555)), BLACK);
    fill((i + 1) * BUTTON_W - 1, 0, 1, HEADER, BLACK);
}

/* While the mouse is over a link, the header says where it leads to. */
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
    if (web->next.address && web->next.told) {
        char size[24];
        size_text(size, (unsigned)web->next.told / 1024 + 1);
        draw_text_in(SMALL, r.x, y, r.w, size, BLACK, RIGHT);
        r.w -= text_width(SMALL, size) + 8;
    }
    const char *text = address_now(web);
    if (web->page && web->over.link >= 0) {
        const char *link = html_link(web->page, web->over.link);
        text = join_address(whole, address_shown(web), link) ? whole : link;
        r.x = draw_text(SMALL, r.x + 1, y, "→ ", BLACK) - 1;
        r.w -= text_width(SMALL, "→ ");
    }
    draw_text_in(SMALL, r.x + 1, y, r.w - 1, text, BLACK, LEFT);
}

/* ---- the mouse ---------------------------------------------------------- */

/* Draw the lines between two places. */
static void redraw_between(struct window *w, int a, int b)
{
    const struct web *web = w->data;
    int top = html_top_of(web->page, min(a, b));
    int bottom = html_top_of(web->page, max(a, b)) + TALLEST;
    if (a != b)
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
        if (web->arrived != arrived || !web->page || web->goal.place >= 0)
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
        if (web->arrived != arrived || !web->page)
            return;
        on = x >= 0 && x < w->w && y >= w->scroll && y < w->scroll + w->h &&
             html_look(web->page, x, y).link == link;
    } while (down);
    web->held = -1;
    redraw(w);
    if (!on)
        return;
    follow(w, address_shown(web), html_link(web->page, link));
}

static void use_control(struct window *w, int i, int x, int clicks, int mods)
{
    struct web *web = w->data;
    unsigned arrived = web->arrived;
    const struct control *c = html_control(web->page, i);
    struct rect r = c->r;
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
        struct rect r = { i * BUTTON_W, 0, BUTTON_W - 1, HEADER - 1 };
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
    web->over = (struct spot){ 0, -1, -1 };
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
    while (web->page && (c = html_control(web->page, i)) && c->kind != FIELD)
        i++;
    start_typing(w, c ? i : ADDRESS);
    if (c)
        scroll_into_view(w, c->r.y - 8, c->r.h + 16);
}

static void enter(struct window *w)
{
    struct web *web = w->data;
    if (web->typing == ADDRESS) {
        int ready = typed_address(written, web->field.text);
        stop_typing(w);
        if (ready)
            follow(w, "/", written);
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
        if (web->next.address)
            stop(w);
        else
            stop_typing(w);
        return;
    }
    if (key == '\n') {
        enter(w);
        return;
    }
    if (web->typing != NOWHERE && field_key(field_now(w), key, e)) {
        redraw_field(w);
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

static void copy(const struct web *web)
{
    int from = min(web->from, web->to), to = max(web->from, web->to);
    if (to - from > LONG)
        busy();
    int n = html_copy(web->page, from, to, 0);
    char *text = malloc((size_t)n + 1);
    if (!text) {
        complain("There isn't enough memory for the clipboard.");
        return;
    }
    html_copy(web->page, from, to, text);
    set_clipboard(text, n);
    free(text);
}

static int can(struct window *w, int command)
{
    const struct web *web = w->data;
    if (command == DO_NEW)
        return 1;
    if (web->typing != NOWHERE)
        return field_can(&web->field, command);
    return web->page && ((command == DO_COPY && web->from != web->to) ||
                         command == DO_SELECT_ALL);
}

static void command(struct window *w, int command)
{
    struct web *web = w->data;
    if (command == DO_NEW) {
        open_web();
    } else if (web->typing != NOWHERE) {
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
    if (web->next.address) {
        come(w);
        return 0;
    }
    return go_on(w) ? 0 : FOREVER;
}

static void tick(struct window *w)
{
    struct web *web = w->data;
    if (w == active)
        redraw_field(w);
    if (web->next.address && ticks() - web->next.since > NOT_SOON) {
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
    while (web->goal.place >= 0 && ticks() - start < SOON && go_on(w))
        ;
}

static void close_web(struct window *w)
{
    struct web *web = w->data;
    stop_reading(web);
    html_free(web->next.page);
    html_free(web->page);
    free(web->next.address);
    for (int i = 0; i < web->count; i++)
        free(web->visits[i].address);
    free(web);
}

static const struct window_kind kind = {
    .flags = SCROLLS | RESIZES, .min_w = 220, .min_h = 80, .line = LINE,
    .header = HEADER, .draw = draw, .draw_header = draw_header,
    .click = click, .click_header = click_header, .key = key, .tick = tick,
    .run = run, .resized = resized, .close = close_web, .can = can,
    .command = command, .pointer = pointer, .pointer_header = pointer_header,
};

static void open_address(const char *address)
{
    struct web *web = malloc(sizeof(*web));
    if (!web) {
        ask(CAUTION, "There isn't enough memory for another window.", "OK");
        return;
    }
    memset(web, 0, sizeof(*web));
    web->here = web->next.fd = web->held = web->x = -1;
    web->goal.place = web->over.link = web->over.control = -1;
    web->typing = NOWHERE;
    struct window *w = open_window(&kind, "Web", WIDTH, HEIGHT, web);
    if (!w) {
        free(web);
        return;
    }
    w->new_item = "New Web Window";
    load(w, address, NEW, anywhere);
}

void open_web(void)
{
    open_address(START);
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
    struct web *web = w->data;
    load(w, written, web->here < 0 ? NEW : web->here, goal_now(w));
}
