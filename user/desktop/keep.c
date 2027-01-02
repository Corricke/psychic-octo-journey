#include "address.h"
#include "desktop.h"
#include "page.h"

/* Keep This Page: a link to it in the start page, which is a file that anybody
 * can change. The links go to the end of the list that is marked for them. If
 * there is none, a new one begins at the end of the page. "make disk" looks for
 * lines as they are written here, to put them into a newer start page. The menu
 * Go has all links in that list, whoever has written them. */

#define MARK   "id=\"kept\""
#define FOLDER "/web"

/* ---- the list in the page ----------------------------------------------- */

/* If a comment begins there, its end, and else the same place. */
static int past_comment(const char *s, int i)
{
    if (s[i] != '<' || !starts(s + i, "<!--"))  /* quick for all others */
        return i;
    for (i += 2; s[i] && !starts(s + i, "-->"); i++)
        ;
    return i;
}

/* Where `text`, which has no capital letters, is in s, from `from` on. -1 if it
 * isn't there. */
static int find(const char *s, int from, const char *text)
{
    for (; s[from = past_comment(s, from)]; from++)
        if (starts(s + from, text))
            return from;
    return -1;
}

/* Where the list that is marked begins, and the place of its end tag. There can
 * be other lists in it. -1 if there is none, or if it has no end. */
static int find_list(const char *s, int *end)
{
    int mark = find(s, 0, MARK), depth = 1;
    *end = -1;
    if (mark < 0)
        return -1;
    for (int i = mark; depth && s[i = past_comment(s, i)]; i++) {
        if (starts(s + i, "</ul>")) {
            *end = i;
            depth--;
        } else if (starts(s + i, "<ul")) {
            depth++;
        }
    }
    while (mark > 0 && s[mark] != '<')
        mark--;
    return *end < 0 ? -1 : mark;
}

/* What is behind the quote at the end of an address there, if it is this one.
 * Else null. */
static const char *behind(const char *s, const char *address)
{
    while (*address) {
        unsigned c = 0;
        uint32_t wanted = 0;
        address += max(utf8_get(address, 4, &wanted), 1);
        s += next_letter(s, ENTITY, 0, &c);
        if (c != wanted)
            return 0;
    }
    return *s == '"' ? s + 1 : 0;
}

static int is_kept(const char *s, const char *address)
{
    static const char link[] = "href=\"";
    for (int i = 0; (i = find(s, i, link)) >= 0; i++)
        if (behind(s + i + sizeof(link) - 1, address))
            return 1;
    return 0;
}

/* The line in the list that keep_page has written for this address, up to *end.
 * -1 if there is none. Whatever else is in a line, somebody else has written
 * it. */
static int line_for(const char *s, const char *address, int *end)
{
    static const char begins[] = "\n<li><a href=\"", ends[] = "</a>";
    int list, i = find_list(s, &list);
    for (; i >= 0 && (i = find(s, i, begins)) >= 0 && i < list; i++) {
        const char *at = behind(s + i + sizeof(begins) - 1, address);
        if (!at || *at != '>')
            continue;
        at += length_until(at, "<\n");
        if (!starts(at, ends))
            continue;
        at += sizeof(ends) - 1;
        at += *at == '\r';
        if (*at == '\n') {
            *end = (int)(at - s);       /* and the line end before it goes */
            return i;
        }
    }
    return -1;
}

/* ---- changing it -------------------------------------------------------- */

/* The whole start page, or a new one if there is none, with *size bytes and a
 * NUL. Null if that can't be, and has been said. */
static char *read_start(int *size)
{
    static const char new[] =
        "<title>Start</title>\n\n<h1>Start</h1>\n\n<ul " MARK ">\n</ul>\n";
    struct dir_entry e;
    char *s, text[300];
    if (look_up(START, &e) && !e.is_dir) {
        s = read_all(START, size);
    } else if ((s = malloc(sizeof(new)))) {
        memcpy(s, new, sizeof(new));
        *size = sizeof(new) - 1;
        if (folder_exists(FOLDER) == 0)
            make_folder(FOLDER);
    } else {
        no_memory();
    }
    if (!s) {
        snprintf(text, sizeof(text), "The start page can't be read.\n%s",
                 why());
        ask(CAUTION, text, "OK");
    }
    return s;
}

/* If something goes wrong, the file stays as it was, and close says so. */
static int is_written(int fd)
{
    if (fd >= 0 && close(fd) == 0)
        return 1;
    complain("The start page can't be changed.");
    return 0;
}

static void write_text(int fd, const char *s)
{
    write(fd, s, (int)strlen(s));
}

static void write_escaped(int fd, const char *s)
{
    const char *part;
    int n;
    while ((part = next_escaped(&s, &n)))
        write(fd, part, n);
}

/* Somebody may have changed the page while the question was there. */
static void take_off(const char *address)
{
    int size, end, at;
    char *page = read_start(&size);
    if (page && (at = line_for(page, address, &end)) >= 0) {
        forget();
        int fd = open(START, O_WRONLY);
        write(fd, page, at);
        write(fd, page + end, size - end);
        is_written(fd);
    }
    free(page);
}

void keep_page(const char *title, const char *address)
{
    int size, end;
    char *page = read_start(&size), text[400];
    if (!page)
        return;
    if (is_kept(page, address)) {
        int is_ours = line_for(page, address, &end) >= 0;
        free(page);
        if (ask(NOTE, "This page is on the start page already.",
                is_ours ? "OK|Take It Off" : "OK") == 1)
            take_off(address);
        return;
    }
    int at, is_new = find_list(page, &at) < 0;
    if (is_new)
        at = find(page, 0, "</body>");
    if (at < 0)
        at = size;

    forget();
    int fd = open(START, O_WRONLY);
    if (fd >= 0) {
        write(fd, page, at);
        if (is_new)
            write_text(fd, "\n<h2>Kept pages</h2>\n\n<ul " MARK ">\n");
        write_text(fd, "<li><a href=\"");
        write_escaped(fd, address);
        write_text(fd, "\">");
        write_escaped(fd, title);
        write_text(fd, "</a>\n");
        if (is_new)
            write_text(fd, "</ul>\n\n");
        write(fd, page + at, size - at);
    }
    free(page);
    if (!is_written(fd))
        return;
    snprintf(text, sizeof(text), "“%s” is on the start page now.", title);
    ask(NOTE, text, "OK");
}

/* ---- the links, for the menu -------------------------------------------- */

static struct {
    char *texts;                /* name and address of each, with their NULs */
    int size, count;
    int places[LINKS_MOST];     /* in texts */
} kept;

int kept_pages(void)
{
    return kept.count;
}

const char *kept_page(int i, const char **address)
{
    const char *name = kept.texts + kept.places[i];
    *address = name + strlen(name) + 1;
    return name;
}

/* 0 if there isn't enough memory. */
static int add_text(const char *s)
{
    int n = (int)strlen(s) + 1;
    char *texts = realloc(kept.texts, (size_t)(kept.size + n));
    if (!texts)
        return 0;
    memcpy(texts + kept.size, s, (size_t)n);
    kept.texts = texts;
    kept.size += n;
    return 1;
}

/* For the menu. A title says at its beginning what it is about, so if it is too
 * wide, its end goes. */
static void shorten(char *name)
{
    static const char more[] = "…";
    int n = (int)strlen(name), dots = text_width(SYSTEM, more);
    if (text_width(SYSTEM, name) <= MENU_ITEM)
        return;
    while ((name[n] & 0xC0) == 0x80 ||
           bytes_width(SYSTEM, name, n) + dots > MENU_ITEM)
        n--;
    n -= name[n - 1] == ' ';
    memcpy(name + n, more, sizeof(more));
}

/* This link has its words between two places, and leads from `base` to
 * somewhere. */
static int add_link(const struct page *p, int link, int from, int to,
                    const char *base, char address[LINK_SIZE])
{
    char name[124];
    const char *leads = html_link(p, link);
    int n = html_copy(p, from, to, 0), at = kept.size;
    char *all = malloc((size_t)n + 1);
    if (!all)
        return 0;
    html_copy(p, from, to, all);
    all[n] = '\0';
    for (char *s = all; *s; s++)        /* it can go over several lines */
        *s = *s == '\n' || *s == '\t' ? ' ' : *s;
    snprintf(name, sizeof(name) - 4, "%s", trim(all));  /* and room for … */
    free(all);
    if (!*name || kept.count == LINKS_MOST)
        return 1;
    shorten(name);
    /* If it is nothing for Web, whoever chooses it gets to hear that. */
    if (!add_text(name) ||
        !add_text(join_address(address, base, leads) ? address : leads))
        return 0;
    kept.places[kept.count++] = at;
    return 1;
}

/* What is a link, and what it says, html.c knows. It only gets the list, and
 * the tag that says where addresses begin. The whole page is freed before that,
 * as it can be long. 0 if there isn't enough memory for all of them. */
static int read_links(char *page)
{
    int list, start = find_list(page, &list), last = -1, link, from, to = 0;
    struct page *p = html_new(SOURCE_HTML);
    char *room = malloc(2 * LINK_SIZE);         /* for two addresses */
    int ok = p && room, tag = find(page, 0, "<base");
    if (ok && start >= 0) {
        if (tag >= 0 && tag < start)
            html_add(p, page + tag, length_until(page + tag, ">") + 1);
        html_add(p, page + start, list - start);
    }
    free(page);
    if (ok) {
        html_end(p, 0);
        while (html_work(p) == HTML_WORKS && !html_height(p))
            ;
        ok = html_height(p) > 0;        /* all of it has been read */
    }
    const char *base = ok && *html_base(p) &&
                       join_address(room + LINK_SIZE, START, html_base(p))
                       ? room + LINK_SIZE : START;
    while (ok && (link = html_next_link(p, &from, &to)) >= 0) {
        if (link != last)               /* the rest of the last one */
            ok = add_link(p, link, from, to, base, room);
        last = link;
    }
    html_free(p);
    free(room);
    return ok;
}

void look_at_kept(void)
{
    static struct dir_entry was;        /* no size: it isn't there */
    static unsigned seen;
    static int known;
    struct dir_entry now;
    struct machine m;
    if (machine_info(&m) < 0 || (known && m.disk_changes == seen))
        return;
    seen = m.disk_changes;
    if (!look_up(START, &now) || now.is_dir)
        memset(&now, 0, sizeof(now));
    if (known && is_unchanged(&now, &was))
        return;
    int size;
    char *page = now.size ? read_all(START, &size) : 0;
    kept.size = kept.count = 0;
    known = page ? read_links(page) : !now.size;
    was = now;
    forget();
}
